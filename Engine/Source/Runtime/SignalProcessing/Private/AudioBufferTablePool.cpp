// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/AudioBufferLifetime.h"

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ScopeLock.h"

namespace Audio
{
	namespace AudioBufferTablePoolPrivate
	{
		// Leaked on purpose: a table returned during static destruction would otherwise take a destroyed
		// lock and push onto a destroyed array, which is a teardown crash nobody can read.
		struct FPoolState
		{
			FCriticalSection Lock;
			TArray<FAudioBufferTable*> FreeTables;
		};

		[[nodiscard]] static FPoolState& GetPoolState()
		{
			static FPoolState* State = new FPoolState();
			return *State;
		}
	}

	FAudioBufferTableRef FAudioBufferTableRef::Acquire(const int32 InNumRows, const int32 InNumFrames, const FName InOwner)
	{
		FAudioBufferTableRef Ref;
		Ref.Table = FAudioBufferTable::Acquire(InNumRows, InNumFrames, InOwner);
		Ref.LeaseId = Ref.Table != nullptr ? Ref.Table->GetTableId() : 0;

		return Ref;
	}

	void FAudioBufferTableRef::Reset()
	{
		if (Table != nullptr)
		{
			FAudioBufferTable::Return(Table, LeaseId);

			Table = nullptr;
			LeaseId = 0;
		}
	}

	FAudioBufferTable* FAudioBufferTable::Acquire(const int32 InNumRows, const int32 InNumFrames, const FName InOwner)
	{
		AudioBufferTablePoolPrivate::FPoolState& State = AudioBufferTablePoolPrivate::GetPoolState();

		FAudioBufferTable* Pooled = nullptr;
		{
			// Only the pop is shared. Re-arming walks every row and the table is this caller's alone once
			// popped, so it stays outside a lock that a voice start can hit on the audio thread.
			FScopeLock Lock(&State.Lock);

			if (!State.FreeTables.IsEmpty())
			{
				Pooled = State.FreeTables.Pop(EAllowShrinking::No);
			}
		}

		if (Pooled != nullptr)
		{
			Pooled->Reinitialize(InNumRows, InNumFrames, InOwner);
			return Pooled;
		}

		FAudioBufferTable* Table = new FAudioBufferTable(InNumRows, InNumFrames, InOwner);
		Table->bFromPool = true;
		return Table;
	}

	void FAudioBufferTable::Return(FAudioBufferTable* InTable, const uint64 InLeaseId)
	{
		if (InTable == nullptr)
		{
			return;
		}

		// Branches rather than asserts because every one of these is unrecoverable with checks compiled out.
		// The id match is what makes it a lease rather than a pointer: a table that has already gone round
		// the pool carries somebody else's id, and returning it on their behalf would free their rows and
		// hand the object to a third graph. A non-zero id alone would not catch that.
		if (!InTable->bFromPool || InLeaseId == 0 || InTable->GetTableId() != InLeaseId)
		{
			ensureMsgf(false,
				TEXT("Returning an audio buffer table that is not this caller's to return: holds id %llu, returning id %llu."),
				static_cast<unsigned long long>(InTable->GetTableId()), static_cast<unsigned long long>(InLeaseId));

			return;
		}

		// No other Acquire can reach the table until it is pushed below, so the log line and a release of up
		// to ~122KB stay outside the lock - returning is a voice stopping, which can be on the audio thread.
		// Holders are a separate matter: one is still free to be inside the table, see below.
		InTable->LogResidency();

		// Before the samples go rather than after, so the window where a holder can still pass the compare
		// is as small as it can be made. It cannot be closed here: a reader already past the compare is
		// inside the table while ReleaseAllRowSamples runs below, and a later re-Acquire can reallocate the
		// row array under it as well. No memory order fixes either - closing it needs the table refcounted,
		// which is the deferred leasing work.
		InTable->TableId.store(0, std::memory_order_release);

		// A pooled table must not pin memory, so any poisoned blocks go now too.
		InTable->ReleaseAllRowSamples();
		InTable->ReleasePoisonedSamples();
		InTable->PublishCounters();

		AudioBufferTablePoolPrivate::FPoolState& State = AudioBufferTablePoolPrivate::GetPoolState();
		FScopeLock Lock(&State.Lock);
		State.FreeTables.Add(InTable);
	}
}
