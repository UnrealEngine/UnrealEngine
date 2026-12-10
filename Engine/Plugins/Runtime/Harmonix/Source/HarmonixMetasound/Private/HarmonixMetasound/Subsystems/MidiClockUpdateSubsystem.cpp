// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/MusicSource/MusicSource.h"
#include "HarmonixMetasound/DataTypes/MidiClock.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MidiClockUpdateSubsystem)

namespace MidiClockUpdateSubsystem
{
	// About 2.7 ms per entry, measured with Fortnite's AudioCallbackBufferFrameSize of 240, so seconds of history.
	// That is about two entries per audio block, so the engine's 1024 frame default spaces them out and holds more.
	// The deepest consumer reaches back by the measured audio latency, which runs to 600 ms over Bluetooth.
	int32 kClockHistorySize = 1024;
}

FCriticalSection UMidiClockUpdateSubsystem::ClockHistoryMapLocker;
TMap<uint32, TWeakPtr<HarmonixMetasound::Analysis::FMidiClockSongPositionHistory>> UMidiClockUpdateSubsystem::ClockHistories;

double UMidiClockUpdateSubsystem::UpdateTimeSeconds = 0.0;

void UMidiClockUpdateSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	EngineSamplingInputDelegate = FCoreDelegates::OnSamplingInput.AddUObject(this, &UMidiClockUpdateSubsystem::CoreDelegatesSamplingInput);
}

void UMidiClockUpdateSubsystem::Deinitialize()
{
	FCoreDelegates::OnSamplingInput.Remove(EngineSamplingInputDelegate);
}

void UMidiClockUpdateSubsystem::TrackMusicClockComponent(UMusicClockComponent* Clock)
{
	check(GEngine);

	UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>();

	check(UpdateSubsystem);

	UpdateSubsystem->TrackMusicClockComponentImpl(Clock);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicClockComponent(UMusicClockComponent* Clock)
{
	if (GEngine)
	{
		if (UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>())
		{
			UpdateSubsystem->StopTrackingMusicClockComponentImpl(Clock);
		}
	}
}

void UMidiClockUpdateSubsystem::TrackMusicSource(UObject* Source)
{
	check(GEngine);
	UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>();
	check(UpdateSubsystem);
	UpdateSubsystem->TrackMusicSourceImpl(Source);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicSource(UObject* Source)
{
	if (GEngine)
	{
		if (UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>())
		{
			UpdateSubsystem->StopTrackingMusicSourceImpl(Source);
		}
	}
}

void UMidiClockUpdateSubsystem::TrackMusicClock(UMusicClock* Clock)
{
	check(GEngine);
	UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>();
	check(UpdateSubsystem);
	UpdateSubsystem->TrackMusicClockImpl(Clock);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicClock(UMusicClock* Clock)
{
	if (GEngine)
	{
		if (UMidiClockUpdateSubsystem* UpdateSubsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>())
		{
			UpdateSubsystem->StopTrackingMusicClockImpl(Clock);
		}
	}
}

double UMidiClockUpdateSubsystem::GetUpdateTimeSeconds()
{
	return UpdateTimeSeconds;
}

uint32 UMidiClockUpdateSubsystem::MakeMidiSongPosAnalyzerAddressHash(const Metasound::Frontend::FAnalyzerAddress& ForAddress)
{
	uint32 AddressHash = GetTypeHashHelper(ForAddress.AnalyzerMemberName);
	AddressHash = HashCombineFast(AddressHash, GetTypeHashHelper(ForAddress.AnalyzerName));
	AddressHash = HashCombineFast(AddressHash, GetTypeHashHelper(ForAddress.DataType));
	AddressHash = HashCombineFast(AddressHash, GetTypeHashHelper(ForAddress.InstanceID));
	AddressHash = HashCombineFast(AddressHash, ForAddress.NodeID.A);
	AddressHash = HashCombineFast(AddressHash, GetTypeHashHelper(ForAddress.OutputName));
	return AddressHash;
}

UMidiClockUpdateSubsystem::FClockHistoryPtr UMidiClockUpdateSubsystem::GetOrCreateClockHistory(const Metasound::Frontend::FAnalyzerAddress& ForAddress)
{
	FScopeLock Lock(&ClockHistoryMapLocker);

	uint32 AddressHash = MakeMidiSongPosAnalyzerAddressHash(ForAddress);

	if (ClockHistories.Contains(AddressHash))
	{
		if (FClockHistoryPtr HistoryPtr = ClockHistories[AddressHash].Pin())
		{
			return HistoryPtr;
		}
		FClockHistoryPtr NewHistory = MakeShared<HarmonixMetasound::Analysis::FMidiClockSongPositionHistory>(MidiClockUpdateSubsystem::kClockHistorySize);
		ClockHistories[AddressHash] = NewHistory;
		return NewHistory;
	}

	for (auto It = ClockHistories.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	FClockHistoryPtr NewHistory = MakeShared<HarmonixMetasound::Analysis::FMidiClockSongPositionHistory>(MidiClockUpdateSubsystem::kClockHistorySize);
	ClockHistories.Add(AddressHash, NewHistory);
	return NewHistory;
}

void UMidiClockUpdateSubsystem::TrackMusicClockComponentImpl(UMusicClockComponent* Clock)
{
	TrackedMusicClockComponents.AddUnique(Clock);

	OnTrackMusicClockComponentDelegate.Broadcast(Clock);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicClockComponentImpl(UMusicClockComponent* Clock)
{
	OnStopTrackingMusicClockComponentDelegate.Broadcast(Clock);

	// Nulled, not removed: a clock event handler can stop a component from inside
	// UpdateUMusicClockComponents, and removing would shift the next component past its iterator.
	// That loop drops nulls.
	const int32 Index = TrackedMusicClockComponents.Find(Clock);
	if (Index != INDEX_NONE)
	{
		TrackedMusicClockComponents[Index] = nullptr;
	}
}

void UMidiClockUpdateSubsystem::TrackMusicSourceImpl(UObject* Source)
{
	check(Source && Source->GetClass()->ImplementsInterface(UMusicSource::StaticClass()));
	TrackedMusicSources.AddUnique(Source);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicSourceImpl(UObject* Source)
{
	TrackedMusicSources.Remove(Source);
}

void UMidiClockUpdateSubsystem::TrackMusicClockImpl(UMusicClock* Clock)
{
	TrackedMusicClocks.AddUnique(Clock);
}

void UMidiClockUpdateSubsystem::StopTrackingMusicClockImpl(UMusicClock* Clock)
{
	TrackedMusicClocks.Remove(Clock);
}

void UMidiClockUpdateSubsystem::UpdateMusicSources()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UpdateMusicSources);

	for (auto It = TrackedMusicSources.CreateIterator(); It; ++It)
	{
		if (UObject* SourceObj = It->Get())
		{
			IMusicSource* Source = Cast<IMusicSource>(SourceObj);
			if (Source)
			{
				Source->Update();
			}
		}
		else
		{
			It.RemoveCurrentSwap();
		}
	}
}

void UMidiClockUpdateSubsystem::UpdateMusicClocks()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UpdateMusicClocks);

	for (auto It = TrackedMusicClocks.CreateIterator(); It; ++It)
	{
		if (UMusicClock* Clock = It->Get())
		{
			Clock->UpdateForGameFrame();
		}
		else
		{
			It.RemoveCurrentSwap();
		}
	}
}

void UMidiClockUpdateSubsystem::BroadcastMusicClockEvents()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BroadcastMusicClockEvents);

	// Handlers can register new clocks while we broadcast (CreateMusicClock is BlueprintCallable),
	// which would otherwise append past the cursor and get broadcast before ever being updated.
	// Nulls don't need compacting here; UpdateMusicClocks() just did it this same tick.
	const int32 NumToBroadcast = TrackedMusicClocks.Num();
	for (int32 Index = 0; Index < NumToBroadcast; ++Index)
	{
		if (UMusicClock* Clock = TrackedMusicClocks[Index].Get())
		{
			Clock->BroadcastEventsForGameFrame();
		}
	}
}

void UMidiClockUpdateSubsystem::CoreDelegatesSamplingInput()
{
	// Update order matters:
	// 1. Music sources produce new time data
	// 2. Music clocks read from sources and compute deltas
	// 3. Music clocks broadcast, once every one of them is at its final position for the frame
	// 4. Finally, MusicClockComponents
	UpdateMusicSources();
	UpdateMusicClocks();
	BroadcastMusicClockEvents();
	UpdateUMusicClockComponents();
}

void UMidiClockUpdateSubsystem::UpdateUMusicClockComponents()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UpdateUMusicClockComponents);

	UpdateTimeSeconds = FPlatformTime::Seconds();
	using IteratorType = TArray<TWeakObjectPtr<UMusicClockComponent>>::TIterator;
	for (IteratorType ClockIterator = TrackedMusicClockComponents.CreateIterator(); ClockIterator; ++ClockIterator)
	{
		if (UMusicClockComponent* MusicClockPtr = ClockIterator->Get())
		{
			MusicClockPtr->UpdateClock();
		}
		else
		{
			ClockIterator.RemoveCurrentSwap();
		}
	}

	OnMusicClockComponentsUpdatedDelegate.Broadcast(TrackedMusicClockComponents);

	for (auto It = ClockHistories.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

// Implement a "tick" method that can be used during automated testing so that
// the test code doesn't need knowledge of how the low-res clocks are being ticked...
void UMidiClockUpdateSubsystem::TickForTesting()
{
	UpdateMusicSources();
	UpdateMusicClocks();
	BroadcastMusicClockEvents();
	UpdateUMusicClockComponents();
}
