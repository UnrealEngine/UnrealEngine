// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFMetrics.h"

#include "Algo/Sort.h"
#include "CoreGlobals.h"
#include "E2E/MTFMetricsInternal.h"
#include "E2E/MTFOpStats.h"
#include "E2E/MTFOpStatsTestHook.h"
#include "E2E/MTFStateChannels.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFMetrics)

namespace UE::MTF::Private
{
	namespace
	{
		TAutoConsoleVariable<bool> CVarMetrics(
			TEXT("MTF.E2E.Metrics"),
			true,
			TEXT("Allow tests to record metrics (counter, max, last value) on workers and read them on the controller. 0 makes the record functions do nothing and the read functions find nothing."));

		// Frame pushes only keep the controller's cached values current between ops, and only after a record; every op reply carries a fresh snapshot.
		constexpr double MetricsMaxPushHz = 10.0;

		struct FWorkerMetrics
		{
			FCriticalSection Lock;
			FMTFMetricSet Set;
			bool bChannelSet = false;

			// Marks the channel dirty from whichever thread records; reset with the channel.
			FMTFStateChannelHandle ChannelHandle;
		};

		FWorkerMetrics& GetWorkerMetrics()
		{
			static FWorkerMetrics Metrics;
			return Metrics;
		}

		FMTFControllerMetricStore ControllerStore;

		bool RecordMetric(FName Name, EMTFMetricKind Kind, double Value)
		{
			if (Name.IsNone() || !IsMetricsEnabled())
			{
				return false;
			}

			FWorkerMetrics& Worker = GetWorkerMetrics();
			FScopeLock ScopeLock(&Worker.Lock);
			const bool bRecorded = Worker.Set.Add(Name, Kind, Value);
			if (bRecorded)
			{
				Worker.ChannelHandle.MarkDirtyFromAnyThread();
			}
			return bRecorded;
		}

		void FillMetricsState(FMTFMetricsState& OutState)
		{
			FWorkerMetrics& Worker = GetWorkerMetrics();
			FScopeLock ScopeLock(&Worker.Lock);
			Worker.Set.ToEntries(OutState.Entries);
		}

		// Latest worker snapshots first, then values recorded in this process, so a process-local last value wins.
		void CollectMetrics(const FMTFControllerMetricStore& Store, TConstArrayView<FMTFMetricEntry> LocalEntries, TArray<FMTFMetricEntry>& OutEntries)
		{
			FMTFMetricSet Combined;
			Store.MergeInto(Combined);
			Combined.Merge(LocalEntries);
			Combined.ToEntries(OutEntries);
		}

		const TCHAR* GetKindText(uint8 Kind)
		{
			switch (static_cast<EMTFMetricKind>(Kind))
			{
			case EMTFMetricKind::Counter:
				return TEXT("counter");
			case EMTFMetricKind::Max:
				return TEXT("max");
			default:
				return TEXT("last");
			}
		}
	}

	bool FMTFControllerMetricStore::ApplyPayload(const FMessageAddress& Worker, FMTFStatePushPayload&& Snapshot, double NowSeconds)
	{
		FScopeLock ScopeLock(&Lock);

		FWorkerSnapshot& Entry = Workers.FindOrAdd(Worker);
		if (Snapshot.Sequence <= Entry.LastSequence)
		{
			return false;
		}

		Entry.LastSequence = Snapshot.Sequence;
		++AppliedSnapshotCount;
		Entry.ReceiveSeconds = NowSeconds;
		Entry.Latest = MoveTemp(Snapshot);
		Entry.bHasValue = true;
		return true;
	}

	void FMTFControllerMetricStore::MergeInto(FMTFMetricSet& OutSet) const
	{
		check(IsInGameThread());

		struct FCopy
		{
			double ReceiveSeconds = 0.0;
			FMTFStatePushPayload Snapshot;
		};

		TArray<FCopy> Copies;
		{
			FScopeLock ScopeLock(&Lock);
			for (const TPair<FMessageAddress, FWorkerSnapshot>& Pair : Workers)
			{
				if (Pair.Value.bHasValue)
				{
					FCopy& Copy = Copies.AddDefaulted_GetRef();
					Copy.ReceiveSeconds = Pair.Value.ReceiveSeconds;
					Copy.Snapshot = Pair.Value.Latest;
				}
			}
		}

		Algo::Sort(Copies, [](const FCopy& A, const FCopy& B)
		{
			return A.ReceiveSeconds < B.ReceiveSeconds;
		});

		for (const FCopy& Copy : Copies)
		{
			FMTFMetricsState State;
			if (UE::MTF::UnmarshalStatePayload(Copy.Snapshot, State))
			{
				OutSet.Merge(State.Entries);
			}
		}
	}

	void FMTFControllerMetricStore::Reset()
	{
		FMTFMetricSet Held;
		MergeInto(Held);

		FScopeLock ScopeLock(&Lock);
		if (!Held.IsEmpty())
		{
			bWorkerValuesToReset = true;
		}

		for (TPair<FMessageAddress, FWorkerSnapshot>& Pair : Workers)
		{
			Pair.Value.Latest = FMTFStatePushPayload();
			Pair.Value.bHasValue = false;
		}
	}

	FMTFControllerMetricStore& GetControllerMetricStore()
	{
		return ControllerStore;
	}

	void EnsureMetricsChannel()
	{
		FWorkerMetrics& Worker = GetWorkerMetrics();
		{
			FScopeLock ScopeLock(&Worker.Lock);
			if (Worker.bChannelSet || Worker.Set.IsEmpty())
			{
				return;
			}
		}

		FMTFStateChannelSettings Settings;
		Settings.MaxPushHz = MetricsMaxPushHz;
		Settings.bPushOnlyWhenDirty = true;

		FMTFStateChannelHandle ChannelHandle;
		TFunction<void(FMTFMetricsState&)> Fill = &FillMetricsState;
		if (UE::MTF::SetStateChannel<FMTFMetricsState>(GetMetricsChannelName(), MoveTemp(Fill), Settings, ChannelHandle))
		{
			FScopeLock ScopeLock(&Worker.Lock);
			Worker.bChannelSet = true;
			Worker.ChannelHandle = ChannelHandle;
		}
	}

	void ResetWorkerMetrics()
	{
		FWorkerMetrics& Worker = GetWorkerMetrics();
		FScopeLock ScopeLock(&Worker.Lock);
		Worker.Set.Reset();
		Worker.bChannelSet = false;
		Worker.ChannelHandle = FMTFStateChannelHandle();
	}
}

bool FMTFMetricSet::Add(FName Name, EMTFMetricKind Kind, double Value)
{
	return Fold(Name, Kind, Value, FPlatformTime::Seconds());
}

void FMTFMetricSet::Merge(TConstArrayView<FMTFMetricEntry> NewEntries)
{
	for (const FMTFMetricEntry& NewEntry : NewEntries)
	{
		Fold(NewEntry.Name, static_cast<EMTFMetricKind>(NewEntry.Kind), NewEntry.Value, NewEntry.UpdateSeconds);
	}
}

void FMTFMetricSet::ToEntries(TArray<FMTFMetricEntry>& OutEntries) const
{
	OutEntries.Reset(Entries.Num());
	for (const TPair<FName, FMTFMetricEntry>& Pair : Entries)
	{
		OutEntries.Add(Pair.Value);
	}

	Algo::Sort(OutEntries, [](const FMTFMetricEntry& A, const FMTFMetricEntry& B)
	{
		return A.Name.LexicalLess(B.Name);
	});
}

bool FMTFMetricSet::Find(FName Name, double& OutValue) const
{
	if (const FMTFMetricEntry* Found = Entries.Find(Name))
	{
		OutValue = Found->Value;
		return true;
	}
	return false;
}

namespace UE::MTF
{
	bool IsMetricsEnabled()
	{
		return Private::CVarMetrics.GetValueOnAnyThread();
	}

	bool AddMetricCounter(FName Name, double Delta)
	{
		return Private::RecordMetric(Name, EMTFMetricKind::Counter, Delta);
	}

	bool RecordMetricMax(FName Name, double Value)
	{
		return Private::RecordMetric(Name, EMTFMetricKind::Max, Value);
	}

	bool SetMetricLast(FName Name, double Value)
	{
		return Private::RecordMetric(Name, EMTFMetricKind::Last, Value);
	}

	void GetControllerMetrics(TArray<FMTFMetricEntry>& OutEntries)
	{
		check(IsInGameThread());

		OutEntries.Reset();
		if (!IsMetricsEnabled())
		{
			return;
		}

		TArray<FMTFMetricEntry> LocalEntries;
		{
			Private::FWorkerMetrics& Worker = Private::GetWorkerMetrics();
			FScopeLock ScopeLock(&Worker.Lock);
			Worker.Set.ToEntries(LocalEntries);
		}
		Private::CollectMetrics(Private::GetControllerMetricStore(), LocalEntries, OutEntries);
	}

	bool GetControllerMetric(FName Name, double& OutValue)
	{
		TArray<FMTFMetricEntry> Entries;
		GetControllerMetrics(Entries);
		for (const FMTFMetricEntry& Entry : Entries)
		{
			if (Entry.Name == Name)
			{
				OutValue = Entry.Value;
				return true;
			}
		}
		return false;
	}

	bool GetControllerMetricsSummaryLine(const FString& Label, FString& OutLine)
	{
		TArray<FMTFMetricEntry> Entries;
		GetControllerMetrics(Entries);
		if (Entries.IsEmpty())
		{
			return false;
		}

		OutLine = FormatMetricsSummaryLine(*Label, Entries);
		return true;
	}

	void ResetControllerMetrics()
	{
		Private::GetControllerMetricStore().Reset();
		Private::ResetWorkerMetricValues();
	}

	FString FormatMetricsSummaryLine(const TCHAR* Label, TConstArrayView<FMTFMetricEntry> Entries)
	{
		FString Line = FString::Printf(TEXT("MTF metrics %ls:"), Label);
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			const FMTFMetricEntry& Entry = Entries[Index];
			Line += FString::Printf(TEXT("%ls %ls=%ls (%ls)"), Index == 0 ? TEXT("") : TEXT(","), *Entry.Name.ToString(), *FString::SanitizeFloat(Entry.Value, 0), Private::GetKindText(Entry.Kind));
		}
		Line += TEXT(";");
		return Line;
	}
}

#if !UE_BUILD_SHIPPING
void UE::MTF::BuildControllerSummaryLinesForTest(const TCHAR* Label, TConstArrayView<FMTFOpStatsTestSample> OpSamples, TConstArrayView<FMTFMetricsTestSnapshot> Snapshots, TConstArrayView<FMTFMetricEntry> LocalEntries, TArray<FString>& OutLines, TArray<FMTFMetricEntry>& OutCombined)
{
	Private::FMTFOpStats Stats;
	for (const FMTFOpStatsTestSample& Sample : OpSamples)
	{
		Stats.Record(Sample.OpName, Sample.ArgBytes, Sample.ReplyBytes, Sample.Seconds, 0.0, Sample.bDeferredRoundTrip);
	}

	Private::FMTFControllerMetricStore Store;
	TMap<int32, FMessageAddress> Addresses;
	for (const FMTFMetricsTestSnapshot& Snapshot : Snapshots)
	{
		FMessageAddress& Address = Addresses.FindOrAdd(Snapshot.WorkerIndex, FMessageAddress::NewAddress());

		FMTFMetricsState State;
		State.Entries = Snapshot.Entries;

		FMTFStatePushPayload Payload;
		Payload.Channel = Private::GetMetricsChannelName();
		Payload.Sequence = Snapshot.Sequence;
		Payload.bUnversioned = true;
		Payload.SchemaHash = GetStateSchemaHash(FMTFMetricsState::StaticStruct());

		FMemoryWriter Writer(Payload.Payload, false);
		FObjectAndNameAsStringProxyArchive Proxy(Writer, false);
		Proxy.SetUseUnversionedPropertySerialization(true);
		FMTFMetricsState::StaticStruct()->SerializeItem(Proxy, &State, nullptr);

		Store.ApplyPayload(Address, MoveTemp(Payload), Snapshot.ReceiveSeconds);
	}

	Private::CollectMetrics(Store, LocalEntries, OutCombined);

	OutLines.Reset();
	Private::ConsumeControllerSummaryLines(Stats, FString(Label), OutCombined, OutLines);
}
#endif

bool FMTFMetricSet::Fold(FName Name, EMTFMetricKind Kind, double Value, double UpdateSeconds)
{
	FMTFMetricEntry* Existing = Entries.Find(Name);
	if (Existing == nullptr)
	{
		FMTFMetricEntry& NewEntry = Entries.Add(Name);
		NewEntry.Name = Name;
		NewEntry.Kind = static_cast<uint8>(Kind);
		NewEntry.Value = Value;
		NewEntry.UpdateSeconds = UpdateSeconds;
		return true;
	}

	if (Existing->Kind != static_cast<uint8>(Kind))
	{
		return false;
	}

	switch (Kind)
	{
	case EMTFMetricKind::Counter:
		Existing->Value += Value;
		break;
	case EMTFMetricKind::Max:
		Existing->Value = FMath::Max(Existing->Value, Value);
		break;
	case EMTFMetricKind::Last:
		if (UpdateSeconds < Existing->UpdateSeconds)
		{
			return true;
		}
		Existing->Value = Value;
		break;
	}

	Existing->UpdateSeconds = FMath::Max(Existing->UpdateSeconds, UpdateSeconds);
	return true;
}

bool UE::MTF::Private::FMTFControllerMetricStore::ConsumeWorkerValuesToReset()
{
	FScopeLock ScopeLock(&Lock);
	const bool bToReset = bWorkerValuesToReset || bWorkerChannelsToReset;
	bWorkerValuesToReset = false;
	bWorkerChannelsToReset = false;
	return bToReset;
}

void UE::MTF::Private::ResetWorkerMetricValues()
{
	FWorkerMetrics& Worker = GetWorkerMetrics();
	FScopeLock ScopeLock(&Worker.Lock);
	Worker.Set.Reset();
}

void UE::MTF::Private::FMTFControllerMetricStore::NoteWorkerStateChannelPush()
{
	FScopeLock ScopeLock(&Lock);
	bWorkerChannelsToReset = true;
}

#if !UE_BUILD_SHIPPING
int32 UE::MTF::GetControllerMetricSnapshotCountForTest()
{
	return Private::GetControllerMetricStore().GetAppliedSnapshotCount();
}
#endif
