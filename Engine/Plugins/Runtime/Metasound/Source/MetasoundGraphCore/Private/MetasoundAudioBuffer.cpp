// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundAudioBuffer.h"
#include "MetasoundDataReferenceMacro.h"

#include "DSP/AudioBufferLifetime.h"
#include "Containers/AllowShrinking.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

DEFINE_METASOUND_DATA_TYPE(Metasound::FAudioBuffer, "Audio");

LLM_DEFINE_TAG(Audio_MetaSound_Silence);

namespace MetasoundAudioBufferPrivate
{
	static Audio::FAlignedFloatBuffer MakeSilence(const int32 InNumFrames)
	{
		LLM_SCOPE_BYTAG(Audio_MetaSound_Silence);
		Audio::FAlignedFloatBuffer Zeros;
		Zeros.SetNumZeroed(InNumFrames);
		return Zeros;
	}

	// Each block is made once and never resized, because render threads hold views into it. The full-size one
	// only exists once a graph runs blocks longer than the usual ones.
	static TArrayView<const float> GetSilence(const int32 InNumSamples)
	{
		constexpr int32 UsualMaxNumFramesPerBlock = 1024;
		if (InNumSamples <= UsualMaxNumFramesPerBlock)
		{
			static const Audio::FAlignedFloatBuffer Silence = MakeSilence(UsualMaxNumFramesPerBlock);
			return TArrayView<const float>(Silence).Left(InNumSamples);
		}

		static const Audio::FAlignedFloatBuffer FullSilence = MakeSilence(Metasound::FOperatorSettings::MaxNumFramesPerBlock);
		return TArrayView<const float>(FullSilence).Left(FMath::Min(InNumSamples, Metasound::FOperatorSettings::MaxNumFramesPerBlock));
	}

	static int32 GBufferLifetimeTableEnabled = 0;
	static FAutoConsoleVariableRef CVarBufferLifetimeTableEnabled(
		TEXT("au.AudioBuffer.UseTable"),
		GBufferLifetimeTableEnabled,
		TEXT("Back MetaSound audio buffers with the executing graph's FAudioBufferTable. Off, every buffer owns its samples inline."),
		ECVF_Default);
}

namespace Metasound
{
	bool ShouldAudioBuffersUseTable()
	{
		return MetasoundAudioBufferPrivate::GBufferLifetimeTableEnabled != 0;
	}

	void FAudioBuffer::SetAudioBufferTable(Audio::FAudioBufferTable* InAudioBufferTable)
	{
		// A returned table issues no handles, so every write would silently become silence.
		checkf(InAudioBufferTable == nullptr || InAudioBufferTable->IsActive(),
			TEXT("Delivering an audio buffer table that is not active."));

		// A nested graph's boundary buffers get the same table from the parent and again from the subgraph.
		// Releasing on the repeat would drop a row an upstream node wrote during the same Reset.
		Audio::FAudioBufferTable* const NewTable = ShouldAudioBuffersUseTable() ? InAudioBufferTable : nullptr;
		if (NewTable == DeliveredTable)
		{
			return;
		}

		// Give the row back while we still hold the table that owns it. Once DeliveredTable has moved on
		// the ids can never match again, so nothing downstream can release it.
		if (DeliveredTable != nullptr && DeliveredTable->GetTableId() == Handle.GetTableId())
		{
			DeliveredTable->Release(Handle);
		}

		DeliveredTable = NewTable;

		// The same table back keeps the handle, and a SetRetained while detached never reached it.
		if (DeliveredTable != nullptr && DeliveredTable->GetTableId() == Handle.GetTableId())
		{
			DeliveredTable->SetRetained(Handle, bRetained);
		}

		// Never written, so there is nothing to keep: a table writes into a row, and without one the first write sizes
		// the inline storage again.
		if (DeliveredTable != nullptr && !Handle.IsBound())
		{
			Buffer.Empty();
		}
	}

	void FAudioBuffer::SetRetained(const bool bInRetained)
	{
		bRetained = bInRetained;
		if (DeliveredTable != nullptr && DeliveredTable->GetTableId() == Handle.GetTableId())
		{
			DeliveredTable->SetRetained(Handle, bInRetained);
		}
	}

	bool FAudioBuffer::IsTableBacked() const
	{
		// Mirrors BindToWritableTable: a zero-length buffer never gets a row, so a node gating on this
		// would otherwise take a fast path and trip the Forward/Claim ensures.
		return DeliveredTable != nullptr && NumSamples > 0;
	}

	bool FAudioBuffer::IsAbsent() const
	{
		return IsUnwrittenBuffer() || GetView().IsEmpty();
	}

	FAudioBuffer::FAudioBuffer(const FAudioBuffer& InOther)
	{
		*this = InOther;
	}

	FAudioBuffer& FAudioBuffer::operator=(const FAudioBuffer& InOther)
	{
		if (this == &InOther)
		{
			return *this;
		}

		NumSamples = InOther.NumSamples;

		const TArrayView<const float> Source = InOther.GetView();

		Audio::FAudioBufferTable* Table = BindToWritableTable();
		if (Table == nullptr)
		{
			// Zero whatever the source does not cover; SetNumUninitialized leaves the tail as garbage.
			Buffer.SetNumUninitialized(NumSamples, EAllowShrinking::No);
			const int32 NumCopied = FMath::Min(NumSamples, Source.Num());
			if (NumCopied > 0)
			{
				FMemory::Memcpy(Buffer.GetData(), Source.GetData(), sizeof(float) * NumCopied);
			}
			if (NumCopied < NumSamples)
			{
				FMemory::Memzero(Buffer.GetData() + NumCopied, sizeof(float) * (NumSamples - NumCopied));
			}
			return *this;
		}

		if (Source.IsEmpty())
		{
			// Silence copies as silence, and costs nothing to carry.
			Table->Release(Handle);
			return *this;
		}

		// A row is the table's frame count whatever the source's length, and checkf is gone in Shipping,
		// so clamp and zero the rest rather than run off the end.
		const TArrayView<float> Destination = Table->GetOrCreateView(Handle, Audio::EAudioBufferInit::Uninitialized);
		ensureMsgf(Destination.Num() == Source.Num(), TEXT("Copying %d samples into a %d sample row."), Source.Num(), Destination.Num());

		const int32 NumCopied = FMath::Min(Destination.Num(), Source.Num());
		if (NumCopied > 0)
		{
			FMemory::Memcpy(Destination.GetData(), Source.GetData(), sizeof(float) * NumCopied);
		}
		if (NumCopied < Destination.Num())
		{
			FMemory::Memzero(Destination.GetData() + NumCopied, sizeof(float) * (Destination.Num() - NumCopied));
		}
		return *this;
	}

	Audio::FAudioBufferTable* FAudioBuffer::GetLiveTable() const
	{
		// Safe to dereference - pooled tables are never freed, they just report a different id.
		return (DeliveredTable != nullptr && DeliveredTable->GetTableId() == Handle.GetTableId())
			? DeliveredTable
			: nullptr;
	}

	TArrayView<const float> FAudioBuffer::GetView() const
	{
		CheckNumUnchanged();

		// Nodes that predate absent buffers index their inputs by block length, so a buffer nobody has written still
		// reads as a block of silence. Only a released row reads absent.
		if (IsUnwrittenBuffer())
		{
			return MetasoundAudioBufferPrivate::GetSilence(NumSamples);
		}

		if (Audio::FAudioBufferTable* Table = GetLiveTable())
		{
			return Table->GetView(Handle);
		}

		// Once a handle exists the row is the truth; inline storage is for buffers that never joined one.
		return Handle.IsBound() ? TArrayView<const float>() : TArrayView<const float>(Buffer);
	}

	TArrayView<const float> FAudioBuffer::GetViewOrSilence() const
	{
		const TArrayView<const float> View = GetView();
		if (!View.IsEmpty())
		{
			return View;
		}

		// Graph blocks are clamped to the silence's length. Only a hand-sized buffer can be longer.
		ensureMsgf(NumSamples <= FOperatorSettings::MaxNumFramesPerBlock, TEXT("%d samples is longer than the silence block."), NumSamples);
		return MetasoundAudioBufferPrivate::GetSilence(NumSamples);
	}

	TArrayView<float> FAudioBuffer::GetOrCreateView()
	{
		CheckNumUnchanged();

		if (Audio::FAudioBufferTable* Table = BindToWritableTable())
		{
			return Table->GetOrCreateView(Handle);
		}

		return TArrayView<float>(Buffer);
	}

	void FAudioBuffer::Forward(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination)
	{
		if (&InSource == &InOutDestination)
		{
			return;
		}

		Audio::FAudioBufferTable* DestinationTable = InOutDestination.BindToWritableTable();
		if (DestinationTable != nullptr && InSource.GetLiveTable() == DestinationTable)
		{
			DestinationTable->Forward(InSource.Handle, InOutDestination.Handle);
			return;
		}

		// The modes mix: an inline source, one on another graph's table, or a destination with no table. Copy, since
		// releasing here would turn a present input into silence.
		if (InSource.IsAbsent())
		{
			InOutDestination.Zero();
			return;
		}
		CopyInto(InSource.GetView(), InOutDestination);
	}

	TArrayView<float> FAudioBuffer::ClaimOrCopy(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination)
	{
		checkf(&InSource != &InOutDestination, TEXT("Claiming a buffer onto itself."));

		Audio::FAudioBufferTable* DestinationTable = InOutDestination.BindToWritableTable();
		if (DestinationTable != nullptr && InSource.GetLiveTable() == DestinationTable && CanClaim(InSource))
		{
			DestinationTable->Claim(const_cast<FAudioBuffer&>(InSource).Handle, InOutDestination.Handle);
			return InOutDestination.GetOrCreateView();
		}

		return CopyInto(InSource.GetViewOrSilence(), InOutDestination);
	}

	TArrayView<float> FAudioBuffer::CopyInto(const TArrayView<const float> InSamples, FAudioBuffer& InOutDestination)
	{
		// A row the destination still shares, from forwarding last block, would be cloned on write; take a fresh one.
		if (Audio::FAudioBufferTable* Table = InOutDestination.GetLiveTable())
		{
			if (Table->GetShareCount(InOutDestination.Handle) > 1)
			{
				Table->Release(InOutDestination.Handle);
			}
		}

		const TArrayView<float> Destination = InOutDestination.GetOrCreateView();
		ensureMsgf(InSamples.Num() == Destination.Num(), TEXT("Copying %d samples into a %d-sample buffer."), InSamples.Num(), Destination.Num());
		FMemory::Memcpy(Destination.GetData(), InSamples.GetData(), FMath::Min(InSamples.Num(), Destination.Num()) * sizeof(float));
		return Destination;
	}

	void FAudioBuffer::ForwardFrom(Audio::FAudioBufferTable& InTable, const Audio::FAudioBufferHandle& InSourceHandle, FAudioBuffer& InOutDestination)
	{
		Audio::FAudioBufferTable* DestinationTable = InOutDestination.BindToWritableTable();
		if (!ensureMsgf(DestinationTable == &InTable,
			TEXT("Forwarding a row into a buffer bound to a different table: source %p (id %llu), destination %p."),
			&InTable, static_cast<unsigned long long>(InTable.GetTableId()), DestinationTable))
		{
			return;
		}

		DestinationTable->Forward(InSourceHandle, InOutDestination.Handle);
	}

	void FAudioBuffer::ForwardTo(const FAudioBuffer& InSource, Audio::FAudioBufferTable& InTable, Audio::FAudioBufferHandle& InOutDestinationHandle)
	{
		Audio::FAudioBufferTable* SourceTable = InSource.GetLiveTable();

		// An absent source forwards nothing and the destination goes absent with it, same as Forward above.
		if (SourceTable == nullptr)
		{
			InTable.Release(InOutDestinationHandle);
			return;
		}

		// A source on another graph's table can't be shared here, so it's copied into a row of this table's own.
		if (SourceTable != &InTable)
		{
			if (InTable.GetShareCount(InOutDestinationHandle) > 1)
			{
				InTable.Release(InOutDestinationHandle);
			}
			const TArrayView<const float> Source = SourceTable->GetView(InSource.Handle);
			if (Source.IsEmpty())
			{
				InTable.Release(InOutDestinationHandle);
				return;
			}
			const TArrayView<float> Destination = InTable.GetOrCreateView(InOutDestinationHandle);
			ensureMsgf(Source.Num() == Destination.Num(), TEXT("Copying %d samples into a %d-sample row."), Source.Num(), Destination.Num());
			FMemory::Memcpy(Destination.GetData(), Source.GetData(), FMath::Min(Source.Num(), Destination.Num()) * sizeof(float));
			return;
		}

		InTable.Forward(InSource.Handle, InOutDestinationHandle);
	}

	bool FAudioBuffer::GatherHandlesForWrite(TArrayView<FAudioBuffer* const> InBuffers, Audio::FAudioBufferTable& InTable, Audio::TStackAudioBufferWriteHandles<>& OutHandles)
	{
		OutHandles.Reset();
		OutHandles.Reserve(InBuffers.Num());

		// A zero-length channel, or one left on another graph's table, has no fast path - the caller goes
		// per-channel instead.
		for (FAudioBuffer* Channel : InBuffers)
		{
			if (Channel->BindToWritableTable() != &InTable)
			{
				OutHandles.Reset();
				return false;
			}

			OutHandles.Add(&Channel->Handle);
		}

		return true;
	}

	void FAudioBuffer::GatherHandlesForRead(TArrayView<const FAudioBuffer* const> InBuffers, Audio::TStackAudioBufferHandles<>& OutHandles)
	{
		OutHandles.Reset();
		OutHandles.Reserve(InBuffers.Num());

		for (const FAudioBuffer* Channel : InBuffers)
		{
			OutHandles.Add(&Channel->Handle);
		}
	}

	bool FAudioBuffer::CanClaim(const FAudioBuffer& InBuffer)
	{
		if (Audio::FAudioBufferTable* Table = InBuffer.GetLiveTable())
		{
			return Table->CanClaim(InBuffer.Handle);
		}

		return false;
	}

	void FAudioBuffer::Claim(const FAudioBuffer& InSource, FAudioBuffer& InOutDestination)
	{
		checkf(&InSource != &InOutDestination, TEXT("Claiming a buffer onto itself."));

		// An ensure and a return, matching Forward - checkf is gone in Shipping and the next line
		// dereferences DestinationTable.
		Audio::FAudioBufferTable* DestinationTable = InOutDestination.BindToWritableTable();
		if (!ensureMsgf(DestinationTable != nullptr && InSource.GetLiveTable() == DestinationTable,
			TEXT("Claiming across graphs, or outside one: source table %p, destination table %p."),
			InSource.GetLiveTable(), DestinationTable))
		{
			return;
		}

		DestinationTable->Claim(const_cast<FAudioBuffer&>(InSource).Handle, InOutDestination.Handle);
	}

	void FAudioBuffer::Zero()
	{
		if (Audio::FAudioBufferTable* Table = GetLiveTable())
		{
			Table->Release(Handle);
			return;
		}

		// Inline zeros once the table is withdrawn. No new handle: Reset runs before consumer counts are set.
		if (DeliveredTable == nullptr)
		{
			Handle = Audio::FAudioBufferHandle();
			Buffer.SetNumUninitialized(NumSamples, EAllowShrinking::No);
		}

		if (!Buffer.IsEmpty())
		{
			FMemory::Memset(Buffer.GetData(), 0, sizeof(float) * Buffer.Num());
		}
	}

	Audio::FAudioBufferTable* FAudioBuffer::BindToWritableTable()
	{
		// A zero-length buffer never gets a row, so the table would not own the handle we hand back.
		if (DeliveredTable != nullptr && NumSamples > 0)
		{
			// Covers both a first write and a pooled operator revived against a different graph.
			if (DeliveredTable->GetTableId() != Handle.GetTableId())
			{
				Handle = DeliveredTable->CreateHandle(PredictedConsumers);
				DeliveredTable->SetRetained(Handle, bRetained);
				Buffer.Empty();
			}

			return DeliveredTable;
		}

		// Give the row back rather than orphaning it until the next sweep. Only ours to release while the
		// ids still agree - a mismatch means the table moved on and the row is not ours any more.
		if (DeliveredTable != nullptr && DeliveredTable->GetTableId() == Handle.GetTableId())
		{
			DeliveredTable->Release(Handle);
		}

		Handle = Audio::FAudioBufferHandle();
		if (Buffer.Num() != NumSamples)
		{
			Buffer.SetNumZeroed(NumSamples, EAllowShrinking::No);
		}
		return nullptr;
	}
}
