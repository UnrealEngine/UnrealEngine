// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReverbVolumeComponent.h"
#include "AudioDevice.h"
#include "AudioGameplayVolumeListener.h"
#include "Sound/ReverbEffect.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ReverbVolumeComponent)

constexpr TCHAR FProxyMutator_Reverb::MutatorReverbName[];

FProxyMutator_Reverb::FProxyMutator_Reverb()
{
	MutatorName = MutatorReverbName;
}

void FProxyMutator_Reverb::Apply(FAudioGameplayVolumeListener& Listener) const
{
	check(IsInAudioThread());

	FAudioDeviceHandle AudioDeviceHandle = FAudioDeviceManager::Get()->GetAudioDevice(Listener.GetOwningDeviceId());
	if (AudioDeviceHandle.IsValid())
	{
		DECLARE_CYCLE_STAT(TEXT("FAudioThreadTask.AGVActivateReverb"), STAT_AGVActivateReverb, STATGROUP_AudioThreadCommands);

		float PriorityAsFloat = static_cast<float>(Priority);
		const float Volume = ReverbSettings.Volume;
		const float FadeTime = ReverbSettings.FadeTime;
		FAudioThread::RunCommandOnGameThread([AudioDeviceHandle, ReverbEffect = ReverbEffectWeak, Volume, FadeTime, PriorityAsFloat]() mutable
		{
			// Do nothing if the reverb effect was garbage collected
			if (AudioDeviceHandle.IsValid() && !ReverbEffect.IsStale())
			{
				static FName NAME_AGVReverb(TEXT("AGVReverb"));
				AudioDeviceHandle->ActivateReverbEffect(ReverbEffect.Get(), NAME_AGVReverb, PriorityAsFloat, Volume, FadeTime);
			}
		}, GET_STATID(STAT_AGVActivateReverb));
	}
}

void FProxyMutator_Reverb::Remove(FAudioGameplayVolumeListener& Listener) const
{
	check(IsInAudioThread());

	FAudioDeviceHandle AudioDeviceHandle = FAudioDeviceManager::Get()->GetAudioDevice(Listener.GetOwningDeviceId());
	if (AudioDeviceHandle.IsValid())
	{
		DECLARE_CYCLE_STAT(TEXT("FAudioThreadTask.AGVDeativateReverb"), STAT_AGVDeactivateReverb, STATGROUP_AudioThreadCommands);

		FAudioThread::RunCommandOnGameThread([AudioDeviceHandle]() mutable
		{
			if (AudioDeviceHandle.IsValid())
			{
				static FName NAME_AGVReverb(TEXT("AGVReverb"));
				AudioDeviceHandle->DeactivateReverbEffect(NAME_AGVReverb);
			}
		}, GET_STATID(STAT_AGVDeactivateReverb));
	}
}

UReverbVolumeComponent::UReverbVolumeComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PayloadType = AudioGameplay::EComponentPayload::AGCP_Listener;
	bAutoActivate = true;
}

void UReverbVolumeComponent::SetReverbSettings(const FReverbSettings& NewReverbSettings)
{
	ReverbSettings = NewReverbSettings;

	// Let the parent volume know we've changed
	NotifyDataChanged();
}

TSharedPtr<FProxyVolumeMutator> UReverbVolumeComponent::FactoryMutator() const
{
	return MakeShared<FProxyMutator_Reverb>();
}

void UReverbVolumeComponent::CopyAudioDataToMutator(TSharedPtr<FProxyVolumeMutator>& Mutator) const
{
	TSharedPtr<FProxyMutator_Reverb> ReverbMutator = StaticCastSharedPtr<FProxyMutator_Reverb>(Mutator);
	ReverbMutator->ReverbSettings = ReverbSettings;
	ReverbMutator->ReverbEffectWeak = ReverbSettings.ReverbEffect;
}

