// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessMonitorSubsystem.h"

#include "AudioMixerDevice.h"
#include "ISubmixBufferListener.h"
#include "Sound/SoundSubmix.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LoudnessMonitorSubsystem)

bool ULoudnessMonitorSubsystem::IsMeasurementAvailable() const
{
	const Audio::FMixerDevice* MixerDevice = GetMixerDevice();
	return MixerDevice && MixerDevice->CanCreateLoudnessMonitor() && Audio::FLoudnessMonitor::IsEnabled();
}

Audio::FLoudnessSegmentId ULoudnessMonitorSubsystem::BeginSegment(const Audio::FLoudnessSegmentSettings& InSettings)
{
	Audio::FLoudnessMonitor* Monitor = GetOrCreateMonitor();
	if (!Monitor)
	{
		return INDEX_NONE;
	}

	ApplyMeasuredSubmix();
	return Monitor->BeginSegment(InSettings);
}

TOptional<Audio::FLoudnessSummary> ULoudnessMonitorSubsystem::CheckpointSegment(Audio::FLoudnessSegmentId InSegmentId)
{
	Audio::FLoudnessMonitor* Monitor = GetMonitor();
	return Monitor ? Monitor->CheckpointSegment(InSegmentId) : TOptional<Audio::FLoudnessSummary>();
}

TOptional<Audio::FLoudnessSummary> ULoudnessMonitorSubsystem::EndSegment(Audio::FLoudnessSegmentId InSegmentId)
{
	Audio::FLoudnessMonitor* Monitor = GetMonitor();
	return Monitor ? Monitor->EndSegment(InSegmentId) : TOptional<Audio::FLoudnessSummary>();
}

void ULoudnessMonitorSubsystem::SetSegmentUserGain(Audio::FLoudnessSegmentId InSegmentId, float InLinearGain)
{
	if (Audio::FLoudnessMonitor* Monitor = GetMonitor())
	{
		Monitor->SetSegmentUserGain(InSegmentId, InLinearGain);
	}
}

void ULoudnessMonitorSubsystem::SetMeasuredSubmix(USoundSubmix* InSubmix)
{
	MeasuredSubmix = InSubmix;
	ApplyMeasuredSubmix();
}

bool ULoudnessMonitorSubsystem::IsMeasuringSubmix() const
{
	const Audio::FLoudnessMonitor* Monitor = GetMonitor();
	return Monitor && Monitor->IsMeasuringSubmixTap();
}

FDelegateHandle ULoudnessMonitorSubsystem::AddLiveReadingListener(Audio::FOnLoudnessLiveReading::FDelegate&& InDelegate)
{
	Audio::FLoudnessMonitor* Monitor = GetOrCreateMonitor();
	if (!Monitor)
	{
		return FDelegateHandle();
	}

	ApplyMeasuredSubmix();
	return Monitor->AddLiveReadingListener(MoveTemp(InDelegate));
}

void ULoudnessMonitorSubsystem::RemoveLiveReadingListener(FDelegateHandle InHandle)
{
	if (Audio::FLoudnessMonitor* Monitor = GetMonitor())
	{
		Monitor->RemoveLiveReadingListener(InHandle);
	}
}

TOptional<Audio::FLoudnessLiveReading> ULoudnessMonitorSubsystem::GetLiveReading()
{
	Audio::FLoudnessMonitor* Monitor = GetMonitor();
	return Monitor ? Monitor->GetLiveReading() : TOptional<Audio::FLoudnessLiveReading>();
}

Audio::FLoudnessMonitor* ULoudnessMonitorSubsystem::GetMonitor()
{
	Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice();
	return MixerDevice ? MixerDevice->GetLoudnessMonitor() : nullptr;
}

const Audio::FLoudnessMonitor* ULoudnessMonitorSubsystem::GetMonitor() const
{
	const Audio::FMixerDevice* MixerDevice = GetMixerDevice();
	return MixerDevice ? MixerDevice->GetLoudnessMonitor() : nullptr;
}

Audio::FLoudnessMonitor* ULoudnessMonitorSubsystem::GetOrCreateMonitor()
{
	Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice();
	return MixerDevice ? MixerDevice->GetOrCreateLoudnessMonitor() : nullptr;
}

void ULoudnessMonitorSubsystem::ApplyMeasuredSubmix()
{
	Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice();
	Audio::FLoudnessMonitor* Monitor = GetOrCreateMonitor();
	if (!MixerDevice || !Monitor)
	{
		return;
	}

	// Removes the tap from a submix that is no longer selected. A monitor replaced by a device re-init lost its registrations with it.
	USoundSubmix* RegisteredOnMonitor = RegisteredSubmixMonitorId == Monitor->GetInstanceId() ? RegisteredSubmix.Get() : nullptr;
	if (RegisteredOnMonitor && RegisteredOnMonitor != MeasuredSubmix)
	{
		MixerDevice->UnregisterSubmixBufferListener(Monitor->GetSubmixTap(), *RegisteredOnMonitor);
	}

	// Registering is idempotent, so the selected submix is registered again without an unregister that would interrupt it. That
	// also covers a submix instance recreated without the listener.
	if (MeasuredSubmix)
	{
		MixerDevice->RegisterSubmixBufferListener(Monitor->GetSubmixTap(), *MeasuredSubmix);
	}
	RegisteredSubmix = MeasuredSubmix;
	RegisteredSubmixMonitorId = Monitor->GetInstanceId();
	Monitor->SetMeasuredSubmixTap(MeasuredSubmix);
}
