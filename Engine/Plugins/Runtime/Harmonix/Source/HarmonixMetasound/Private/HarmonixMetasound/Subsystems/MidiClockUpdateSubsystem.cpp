// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/DataTypes/MidiClock.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MidiClockUpdateSubsystem)

namespace MidiClockUpdateSubsystem
{
	int32 kClockHistorySize = 100;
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

	TrackedMusicClockComponents.Remove(Clock);
}

void UMidiClockUpdateSubsystem::CoreDelegatesSamplingInput()
{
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
	UpdateUMusicClockComponents();
}
