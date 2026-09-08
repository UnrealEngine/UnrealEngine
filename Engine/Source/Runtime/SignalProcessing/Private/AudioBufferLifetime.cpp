// Copyright Epic Games, Inc. All Rights Reserved.

#include "DSP/AudioBufferLifetime.h"

#include "AudioBufferTableRegistry.h"

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "DSP/AlignedBuffer.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "SignalProcessingModule.h"
#include "Templates/UnrealTemplate.h"

#define UE_AUDIO_BUFFER_ALLOCATOR_FMEMORY 0

#ifndef UE_AUDIO_BUFFER_ALLOCATOR
	#define UE_AUDIO_BUFFER_ALLOCATOR UE_AUDIO_BUFFER_ALLOCATOR_FMEMORY
#endif

namespace Audio::AudioBufferMemory
{
#if UE_AUDIO_BUFFER_ALLOCATOR == UE_AUDIO_BUFFER_ALLOCATOR_FMEMORY

	void* Malloc(const SIZE_T InNumBytes)
	{
		// GMalloc by default.
		return FMemory::Malloc(InNumBytes, AUDIO_BUFFER_ALIGNMENT);
	}

	void Free(void* InPtr)
	{
		FMemory::Free(InPtr);
	}

#else
	#error "Unknown UE_AUDIO_BUFFER_ALLOCATOR."
#endif
}

namespace Audio
{
	FAudioBufferTable::FAudioBufferTable(const int32 InNumRows, const int32 InNumFrames, const FName InOwner)
		: NumFrames(InNumFrames)
		, Owner(InOwner)
	{
		check(InNumRows >= 0);
		check(InNumFrames > 0);

		InitialNumRows = InNumRows;
		Rows.AddDefaulted(InNumRows);

		FreeRows.Reserve(InNumRows);
		ResidentRows.Reserve(InNumRows);
		for (int32 Index = InNumRows - 1; Index >= 0; --Index)
		{
			FreeRows.Add(Index);
		}

		TableId = AudioBufferTableRegistry::Register(this);
	}

	FAudioBufferTable::~FAudioBufferTable()
	{
		AudioBufferTableRegistry::Unregister(TableId);

		// Declared against peak resident is the measurement that says whether sparsity is buying anything on
		// a real graph. It lives here rather than in the host because a table dies exactly once, whereas a
		// host may never reach the teardown path it would otherwise report from - MetaSound's operator
		// caching does not run under automation, which is where this needs to be readable. Rows free their
		// own samples, so the resident count is a report rather than a leak.
		// NumFrames is in here so the allocation traffic is derivable from the line rather than guessed at:
		// materialized * NumFrames * sizeof(float) is the bytes that went through AudioBufferMemory.
		UE_LOGF(LogSignalProcessing, Verbose,
			"Audio buffer table %llu '%ls': %d frames/row, %d row(s) declared (+%d grown), %d peak resident, "
			"%d materialized over %d block(s), %d clone(s), %d resident at destruction.",
			static_cast<unsigned long long>(TableId), *Owner.ToString(), NumFrames, InitialNumRows,
			GetNumRowsGrown(), PeakResidentRows, NumRowsMaterialized, NumBlocks, NumClones,
			ResidentRows.Num());
	}

	FAudioBufferTable* FAudioBufferTable::Find(const uint64 InTableId)
	{
		return AudioBufferTableRegistry::Find(InTableId);
	}

	FAudioBufferHandle FAudioBufferTable::CreateHandle(const int32 InPredictedConsumers, const FName InOwnerId)
	{
		check(InPredictedConsumers >= 0);

		FAudioBufferHandle Handle;
		Handle.TableId = TableId;
		Handle.PredictedConsumers = InPredictedConsumers;
		Handle.OwnerId = InOwnerId;
		return Handle;
	}

	TArrayView<float> FAudioBufferTable::GetOrCreateView(FAudioBufferHandle& InOutHandle, const EAudioBufferInit InInit)
	{
		// An unregistered table issues only unbound handles, so it has no row to write through. Nothing
		// routed through FAudioBuffer reaches this - an unbound handle sends it to its own storage instead -
		// so this is the direct caller degrading rather than the assert below firing on a handle that is
		// not wrong so much as never issued.
		if (!ensureMsgf(IsRegistered(), TEXT("Writing through an audio buffer table that could not be registered.")))
		{
			return TArrayView<float>();
		}

		checkf(OwnsHandle(InOutHandle), TEXT("Writing through a handle this table did not issue."));

		if (FAudioBufferRow* Existing = FindLiveRow(InOutHandle))
		{
			if (Existing->ShareCount > 1)
			{
				return CloneForWrite(InOutHandle);
			}

			return Existing->GetMutableSamples();
		}

		const int32 RowIndex = AllocateRow(InInit);
		FAudioBufferRow& Row = Rows[RowIndex];

		Row.ShareCount = 1;
		Row.LiveConsumers = InOutHandle.PredictedConsumers;
		Row.OwnerId = InOutHandle.OwnerId.GetDisplayIndex();

		InOutHandle.RowIndex = RowIndex;
		InOutHandle.Generation = Row.Generation;

		return Row.GetMutableSamples();
	}

	TArrayView<float> FAudioBufferTable::CloneForWrite(FAudioBufferHandle& InOutHandle)
	{
		const int32 SourceIndex = InOutHandle.RowIndex;

		// ensure, not check: the audio is right either way, just slower, and a licensee node should not crash
		// for it. Reaching here means a node wrote through a row somebody else still holds - ask CanClaim.
		ensureMsgf(false, TEXT("Audio buffer row cloned on write by '%s'. Ask CanClaim before writing in place."),
			*InOutHandle.GetOwnerId().ToString());

		// Uninitialized because every frame is about to be overwritten by the copy.
		const int32 CloneIndex = AllocateRow(EAudioBufferInit::Uninitialized);

		const TArrayView<float> Clone = Rows[CloneIndex].GetMutableSamples();
		FMemory::Memcpy(Clone.GetData(), Rows[SourceIndex].Samples.Get(), GetRowBytes());

		// The source keeps its consumer total for the reason Release gives, and loses only this reference.
		// It cannot reach zero here, because a row with a single holder would not have been cloned.
		--Rows[SourceIndex].ShareCount;
		check(Rows[SourceIndex].ShareCount >= 1);

		FAudioBufferRow& CloneRow = Rows[CloneIndex];
		CloneRow.ShareCount = 1;
		CloneRow.LiveConsumers = InOutHandle.PredictedConsumers;
		CloneRow.OwnerId = InOutHandle.OwnerId.GetDisplayIndex();

		InOutHandle.RowIndex = CloneIndex;
		InOutHandle.Generation = CloneRow.Generation;

		++NumClones;

		return Clone;
	}

	void FAudioBufferTable::RecycleAllRows()
	{
		// Taking the last one each time makes every removal from the resident list a bare pop, with no
		// back-index to repair. A silent graph costs one branch.
		while (!ResidentRows.IsEmpty())
		{
			RecycleRow(ResidentRows.Last());
		}

		check(FreeRows.Num() == Rows.Num());

		// Counted here rather than in the host, because this is what a block boundary *is* to the table.
		// It stays zero while nothing sweeps, which is itself the finding worth reading.
		++NumBlocks;
	}

	void FAudioBufferTable::Forward(const FAudioBufferHandle& InSource, FAudioBufferHandle& InOutDestination)
	{
		checkf(OwnsHandle(InSource) && OwnsHandle(InOutDestination),
			TEXT("Forwarding between handles this table did not issue."));
		checkf(&InSource != &InOutDestination, TEXT("Forwarding a handle onto itself."));

		Release(InOutDestination);

		FAudioBufferRow* Row = FindLiveRow(InSource);
		if (Row == nullptr)
		{
			return;
		}

		++Row->ShareCount;

		// The row's count is the total across every handle referring to it, so a second holder brings its
		// own readers with it.
		Row->LiveConsumers += InOutDestination.PredictedConsumers;

		InOutDestination.RowIndex = InSource.RowIndex;
		InOutDestination.Generation = InSource.Generation;
	}

	bool FAudioBufferTable::CanClaim(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);

		// An unset predicted count leaves LiveConsumers at zero, which fails this and is the right
		// answer: nothing is known about who still reads the row, so moving it would be a guess.
		return Row != nullptr && Row->ShareCount == 1 && Row->LiveConsumers == 1;
	}

	void FAudioBufferTable::Claim(FAudioBufferHandle& InOutSource, FAudioBufferHandle& InOutDestination)
	{
		checkf(&InOutSource != &InOutDestination, TEXT("Claiming a handle onto itself."));
		checkf(OwnsHandle(InOutDestination), TEXT("Claiming into a handle this table did not issue."));
		checkf(CanClaim(InOutSource),
			TEXT("Claiming a row that is shared or still has consumers to run. Forward it instead."));

		Release(InOutDestination);

		FAudioBufferRow* Row = FindLiveRow(InOutSource);
		check(Row != nullptr);

		// A move, not a share: the share count stays at one, which is the whole point - it leaves the
		// destination free to write through the memory rather than clone it. The row changes hands with
		// it, because the destination is what will write there next.
		Row->LiveConsumers = InOutDestination.PredictedConsumers;
		Row->OwnerId = InOutDestination.OwnerId.GetDisplayIndex();

		const int32 RowIndex = InOutSource.RowIndex;

		InOutDestination.RowIndex = RowIndex;
		InOutDestination.Generation = InOutSource.Generation;

		InOutSource.RowIndex = INDEX_NONE;
		InOutSource.Generation = 0;
	}

	TArrayView<const float> FAudioBufferTable::GetView(const FAudioBufferHandle& InHandle) const
	{
		if (const FAudioBufferRow* Row = FindLiveRow(InHandle))
		{
			return Row->GetSamples();
		}

		return TArrayView<const float>();
	}

	void FAudioBufferTable::Release(FAudioBufferHandle& InOutHandle)
	{
		FAudioBufferRow* Row = FindLiveRow(InOutHandle);
		const int32 RowIndex = InOutHandle.RowIndex;

		// The table binding and the predicted count survive: a handle is issued once at bind and
		// writes again next block. Only its reference to this row goes.
		InOutHandle.RowIndex = INDEX_NONE;
		InOutHandle.Generation = 0;

		if (Row == nullptr)
		{
			return;
		}

		// Only the share count moves. A released handle's unrun consumers stay in the row's total, so a
		// row someone forwarded and then dropped early recycles on the last holder rather than the last
		// read - late, but never early. Subtracting the handle's contribution instead would recycle
		// under a reader whenever some of that handle's consumers had already run, and the row does not
		// record which ones those were.
		if (--Row->ShareCount <= 0)
		{
			RecycleRow(RowIndex);
		}
	}

	void FAudioBufferTable::NotifyConsumerFinished(const FAudioBufferHandle& InHandle)
	{
		// Unset, not "no consumers" - counting down from a number nobody populated would recycle on a
		// guess, and the first consumer to finish would take the row out from under all the others.
		if (InHandle.GetPredictedConsumers() == 0)
		{
			return;
		}

		FAudioBufferRow* Row = FindLiveRow(InHandle);
		if (Row == nullptr)
		{
			return;
		}

		if (--Row->LiveConsumers <= 0)
		{
			RecycleRow(InHandle.RowIndex);
		}
	}

	bool FAudioBufferTable::IsResident(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr && Row->IsResident();
	}

	bool FAudioBufferTable::IsStale(const FAudioBufferHandle& InHandle) const
	{
		checkf(!InHandle.IsBound() || OwnsHandle(InHandle), TEXT("Handle belongs to another audio buffer table."));

		// Never materialized is absent, not stale. The two are only worth separating in diagnostics -
		// every read path treats them alike.
		if (!InHandle.IsBound() || !InHandle.HasRow())
		{
			return false;
		}

		return Rows[InHandle.RowIndex].Generation != InHandle.Generation;
	}

	bool FAudioBufferTable::OwnsHandle(const FAudioBufferHandle& InHandle) const
	{
		return InHandle.IsBound() && InHandle.TableId == TableId;
	}

	int32 FAudioBufferTable::GetLiveConsumers(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr ? Row->LiveConsumers : 0;
	}

	int32 FAudioBufferTable::GetShareCount(const FAudioBufferHandle& InHandle) const
	{
		const FAudioBufferRow* Row = FindLiveRow(InHandle);
		return Row != nullptr ? Row->ShareCount : 0;
	}

	const FAudioBufferRow* FAudioBufferTable::FindLiveRow(const FAudioBufferHandle& InHandle) const
	{
		checkf(!InHandle.IsBound() || OwnsHandle(InHandle), TEXT("Handle belongs to another audio buffer table."));

		if (!InHandle.IsBound() || !InHandle.HasRow())
		{
			return nullptr;
		}

		const FAudioBufferRow& Row = Rows[InHandle.RowIndex];
		return Row.Generation == InHandle.Generation ? &Row : nullptr;
	}

	FAudioBufferRow* FAudioBufferTable::FindLiveRow(const FAudioBufferHandle& InHandle)
	{
		return const_cast<FAudioBufferRow*>(AsConst(*this).FindLiveRow(InHandle));
	}

	int32 FAudioBufferTable::AllocateRow(const EAudioBufferInit InInit)
	{
		const SIZE_T NumBytes = GetRowBytes();
		float* Samples = static_cast<float*>(AudioBufferMemory::Malloc(NumBytes));
		check(Samples != nullptr);

		if (InInit == EAudioBufferInit::Zeroed)
		{
			FMemory::Memzero(Samples, NumBytes);
		}

		// Claimed after the allocation so a growing row array cannot invalidate a caller's reference.
		const int32 RowIndex = TakeFreeRow();
		FAudioBufferRow& Row = Rows[RowIndex];

		Row.Samples = FAudioBufferSamples(Samples);
		Row.NumFrames = NumFrames;

		++NumRowsMaterialized;

		Row.ResidentSlot = ResidentRows.Add(RowIndex);
		PeakResidentRows = FMath::Max(PeakResidentRows, ResidentRows.Num());

		return RowIndex;
	}

	int32 FAudioBufferTable::TakeFreeRow()
	{
		if (!FreeRows.IsEmpty())
		{
			return FreeRows.Pop(EAllowShrinking::No);
		}

		// Growing beats failing, and it is free to allow: handles hold indices rather than pointers, so
		// nothing outstanding is invalidated by the reallocation.
		return Rows.AddDefaulted();
	}

	void FAudioBufferTable::RecycleRow(const int32 InRowIndex)
	{
		FAudioBufferRow& Row = Rows[InRowIndex];

		// Callers reach this only through a live row, and parking a row twice would hand one index to two
		// handles - so this is enforced rather than tolerated.
		check(Row.IsResident());

		Row.Samples.Reset();
		Row.NumFrames = 0;

		// Swapped out, so the row moved into this slot has to be told where it now lives.
		const int32 VacatedSlot = Row.ResidentSlot;
		ResidentRows.RemoveAtSwap(VacatedSlot, EAllowShrinking::No);
		if (ResidentRows.IsValidIndex(VacatedSlot))
		{
			Rows[ResidentRows[VacatedSlot]].ResidentSlot = VacatedSlot;
		}
		Row.ResidentSlot = INDEX_NONE;

		Row.LiveConsumers = 0;
		Row.ShareCount = 0;
		Row.OwnerId = FNameEntryId();

		// Nothing is told, and nothing repairs the handles still referring to this row. They compare their
		// generation against this one at next use and read absent, which is the same state as
		// never-written - so no consumer needs a new case, and the next write heals the handle.
		++Row.Generation;

		FreeRows.Add(InRowIndex);
	}

	SIZE_T FAudioBufferTable::GetRowBytes() const
	{
		return static_cast<SIZE_T>(NumFrames) * sizeof(float);
	}
}

#undef UE_AUDIO_BUFFER_ALLOCATOR_FMEMORY
