// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SoundControlBusMix.h"

#include "Audio/AudioAddressPattern.h"
#include "AudioDevice.h"
#include "AudioModulation.h"
#include "AudioModulationLogging.h"
#include "AudioModulationProfileSerializer.h"
#include "AudioModulationStatics.h"
#include "Engine/World.h"
#include "SoundControlBus.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundControlBusMix)

#if WITH_EDITOR
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioModulation"

#if WITH_EDITOR
namespace AudioModulation
{
	namespace SoundControlBusMixPrivate
	{
		// Per mix, the audio devices its editor buttons activated it on while inactive, deactivated when no details panel shows it.
		TMap<TWeakObjectPtr<const USoundControlBusMix>, TSet<Audio::FDeviceId>> EditorActivatedMixes;

		// True while a mix's editor buttons are activating it.
		bool bIsEditorButtonActivation = false;

		void IterateModulationManagersWithDeviceId(TFunctionRef<void(Audio::FDeviceId, FAudioModulationManager&)> InFunction)
		{
			if (FAudioDeviceManager* const DeviceManager = FAudioDeviceManager::Get())
			{
				DeviceManager->IterateOverAllDevices([&InFunction](Audio::FDeviceId InDeviceId, FAudioDevice* InAudioDevice)
				{
					if (InAudioDevice && InAudioDevice->IsModulationPluginEnabled() && InAudioDevice->ModulationInterface.IsValid())
					{
						InFunction(InDeviceId, *static_cast<FAudioModulationManager*>(InAudioDevice->ModulationInterface.Get()));
					}
				});
			}
		}

		TSet<Audio::FDeviceId> GetInactiveDevices(const USoundControlBusMix& InMix)
		{
			TSet<Audio::FDeviceId> InactiveDevices;
			IterateModulationManagersWithDeviceId([&InMix, &InactiveDevices](Audio::FDeviceId InDeviceId, FAudioModulationManager& OutModulation)
			{
				if (!OutModulation.IsBusMixActive(InMix))
				{
					InactiveDevices.Add(InDeviceId);
				}
			});

			return InactiveDevices;
		}

		// Tracks the devices the mix is inactive on, so editor button activations there are deactivated once no details panel shows it.
		void TrackInactiveDevices(const USoundControlBusMix& InMix)
		{
			TSet<Audio::FDeviceId> InactiveDevices = GetInactiveDevices(InMix);
			if (!InactiveDevices.IsEmpty())
			{
				EditorActivatedMixes.FindOrAdd(&InMix).Append(MoveTemp(InactiveDevices));
			}
		}

		bool IsTrueOnAnyModulationManager(TFunctionRef<bool(const FAudioModulationManager&)> InPredicate)
		{
			bool bIsTrue = false;
			IterateModulationManagers([&InPredicate, &bIsTrue](FAudioModulationManager& InModulation)
			{
				bIsTrue |= InPredicate(InModulation);
			});

			return bIsTrue;
		}

#if ENABLE_AUDIO_DEBUG
		// Only considers the devices the mix's debug solo & mute can be set on, so devices it isn't active on don't affect it. False if there are none.
		bool IsTrueOnAllSettableModulationManagers(const USoundControlBusMix& InMix, TFunctionRef<bool(const FAudioModulationManager&)> InPredicate)
		{
			bool bAnySettable = false;
			bool bIsTrueOnAll = true;
			IterateModulationManagers([&InMix, &InPredicate, &bAnySettable, &bIsTrueOnAll](FAudioModulationManager& InModulation)
			{
				if (!InModulation.CanSetDebugBusMixSoloMute(InMix.GetUniqueID()))
				{
					return;
				}

				bAnySettable = true;
				bIsTrueOnAll &= InPredicate(InModulation);
			});

			return bAnySettable && bIsTrueOnAll;
		}
#endif // ENABLE_AUDIO_DEBUG
	} // namespace SoundControlBusMixPrivate
} // namespace AudioModulation
#endif // WITH_EDITOR

FSoundControlBusMixStage::FSoundControlBusMixStage()
	: Bus(nullptr)
{
}

FSoundControlBusMixStage::FSoundControlBusMixStage(USoundControlBus* InBus, const float TargetValue)
	: Bus(InBus)
{
	Value.TargetValue = TargetValue;
}

USoundControlBusMix::USoundControlBusMix(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void USoundControlBusMix::BeginDestroy()
{
	using namespace AudioModulation;

#if WITH_EDITOR
	SoundControlBusMixPrivate::EditorActivatedMixes.Remove(this);
#endif // WITH_EDITOR

	if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
	{
		DeviceManager->IterateOverAllDevices([this](::Audio::FDeviceId DeviceId, FAudioDevice* AudioDevice)
			{
				if (AudioDevice->IsModulationPluginEnabled())
				{
					if (IAudioModulationManager* ModulationInterface = AudioDevice->ModulationInterface.Get())
					{
						FAudioModulationManager* Modulation = static_cast<FAudioModulationManager*>(ModulationInterface);
						check(Modulation);

#if ENABLE_AUDIO_DEBUG
						// Cleared now rather than when the mix stops, as a new mix reusing this id could otherwise inherit it before the stop is processed
						Modulation->SetDebugBusMixSolo(GetUniqueID(), false);
						Modulation->SetDebugBusMixMute(GetUniqueID(), false);
#endif // ENABLE_AUDIO_DEBUG

						Modulation->DeactivateBusMix(*this);
					}
				}
			});
	}

	// Call parent destroy at end to ensure object is in a valid state for the modulation manager to clean up first
	Super::BeginDestroy();
}

void USoundControlBusMix::ActivateMix()
{
#if WITH_EDITOR
	AudioModulation::SoundControlBusMixPrivate::TrackInactiveDevices(*this);

	TGuardValue<bool> EditorButtonActivationGuard(AudioModulation::SoundControlBusMixPrivate::bIsEditorButtonActivation, true);
#endif // WITH_EDITOR

	AudioModulation::IterateModulationManagers([this](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.ActivateBusMix(*this);
	});
}

void USoundControlBusMix::DeactivateMix()
{
#if WITH_EDITOR
	AudioModulation::SoundControlBusMixPrivate::EditorActivatedMixes.Remove(this);
#endif // WITH_EDITOR

	AudioModulation::IterateModulationManagers([this](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.DeactivateBusMix(*this);
	});
}

void USoundControlBusMix::DeactivateAllMixes()
{
#if WITH_EDITOR
	AudioModulation::SoundControlBusMixPrivate::EditorActivatedMixes.Reset();
#endif // WITH_EDITOR

	AudioModulation::IterateModulationManagers([this](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.DeactivateAllBusMixes();
	});
}

void USoundControlBusMix::LoadMixFromProfile()
{
	const bool bSucceeded = AudioModulation::FProfileSerializer::Deserialize(ProfileIndex, *this);
#if WITH_EDITOR
	if (bSucceeded)
	{
		FNotificationInfo Info(FText::Format(
			LOCTEXT("SoundControlBusMix_LoadSucceeded", "'Control Bus Mix '{0}' profile {1} loaded successfully."),
			FText::FromName(GetFName()),
			FText::AsNumber(ProfileIndex)
		));
		Info.bFireAndForget = true;
		Info.ExpireDuration = 2.0f;
		Info.bUseThrobber = true;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
#endif // WITH_EDITOR

	ActivateMix();
}

#if WITH_EDITOR
void USoundControlBusMix::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	OnPropertyChanged(InPropertyChangedEvent.Property, InPropertyChangedEvent.ChangeType);
	Super::PostEditChangeProperty(InPropertyChangedEvent);
}

void USoundControlBusMix::PostEditChangeChainProperty(FPropertyChangedChainEvent& InPropertyChangedEvent)
{
	OnPropertyChanged(InPropertyChangedEvent.Property, InPropertyChangedEvent.ChangeType);
	Super::PostEditChangeChainProperty(InPropertyChangedEvent);
}

void USoundControlBusMix::OnPropertyChanged(FProperty* Property, EPropertyChangeType::Type InChangeType)
{
	// Bypass is applied on its own, as updating the whole mix would reset its timer and retrigger its attack
	if (Property && Property->GetFName() == GET_MEMBER_NAME_CHECKED(USoundControlBusMix, bBypass))
	{
		AudioModulation::IterateModulationManagers([this](AudioModulation::FAudioModulationManager& OutModulation)
		{
			OutModulation.SetBusMixBypass(*this, bBypass);
		});
		return;
	}

	if (Property)
	{
		if (InChangeType == EPropertyChangeType::Interactive || InChangeType == EPropertyChangeType::ValueSet)
		{
			if ((Property->GetFName() == GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, TargetValue))
				|| (Property->GetFName() == GET_MEMBER_NAME_CHECKED(FSoundControlBusMixStage, Bus)))
			{
				for (FSoundControlBusMixStage& Stage : MixStages)
				{
					if (Stage.Bus)
					{
						float UnitValue = Stage.Value.TargetValue;
						if (USoundModulationParameter* Parameter = Stage.Bus->Parameter)
						{
							// Clamp the normalized values--either to the normalized [0,1] range or to the parameter-specified "unclamped" range.
							// The normalized value is not clamped in the ConvertNormalizedToUnit function below, so we do it here.
							if (!Parameter->IsModulationParameterClamped())
							{
								const TRange<float> Range = Parameter->GetNormalizedLimits();
								Stage.Value.TargetValue = FMath::Clamp(Stage.Value.TargetValue, Range.GetLowerBoundValue(), Range.GetUpperBoundValue());
							}
							else
							{
								Stage.Value.TargetValue = FMath::Clamp(Stage.Value.TargetValue, 0.0f, 1.0f);
							}
							
							UnitValue = Parameter->ConvertNormalizedToUnit(Stage.Value.TargetValue);
						}

						if (!FMath::IsNearlyEqual(Stage.Value.TargetUnitValue, UnitValue, KINDA_SMALL_NUMBER))
						{
							Stage.Value.TargetUnitValue = UnitValue;
						}
					}
				}
			}
		}
	}

	AudioModulation::IterateModulationManagers([this](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.UpdateMix(*this);
	});
}

#if ENABLE_AUDIO_DEBUG
void USoundControlBusMix::SetDebugSoloed(bool bInSoloed)
{
	AudioModulation::IterateModulationManagers([this, bInSoloed](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.SetDebugBusMixSolo(GetUniqueID(), bInSoloed);
	});
}

void USoundControlBusMix::SetDebugMuted(bool bInMuted)
{
	AudioModulation::IterateModulationManagers([this, bInMuted](AudioModulation::FAudioModulationManager& OutModulation)
	{
		OutModulation.SetDebugBusMixMute(GetUniqueID(), bInMuted);
	});
}

bool USoundControlBusMix::IsDebugSoloed() const
{
	return AudioModulation::SoundControlBusMixPrivate::IsTrueOnAllSettableModulationManagers(*this, [this](const AudioModulation::FAudioModulationManager& InModulation)
	{
		return InModulation.IsDebugBusMixSoloed(GetUniqueID());
	});
}

bool USoundControlBusMix::IsDebugMuted() const
{
	return AudioModulation::SoundControlBusMixPrivate::IsTrueOnAllSettableModulationManagers(*this, [this](const AudioModulation::FAudioModulationManager& InModulation)
	{
		return InModulation.IsDebugBusMixMuted(GetUniqueID());
	});
}

bool USoundControlBusMix::IsDebugExplicitlyMuted() const
{
	return AudioModulation::SoundControlBusMixPrivate::IsTrueOnAllSettableModulationManagers(*this, [this](const AudioModulation::FAudioModulationManager& InModulation)
	{
		return InModulation.IsDebugBusMixExplicitlyMuted(GetUniqueID());
	});
}

bool USoundControlBusMix::CanSetDebugSoloMute() const
{
	return AudioModulation::SoundControlBusMixPrivate::IsTrueOnAnyModulationManager([this](const AudioModulation::FAudioModulationManager& InModulation)
	{
		return InModulation.CanSetDebugBusMixSoloMute(GetUniqueID());
	});
}
#endif // ENABLE_AUDIO_DEBUG

void USoundControlBusMix::DeactivateIfActivatedInEditor()
{
	TSet<Audio::FDeviceId> EditorActivatedDevices;
	if (AudioModulation::SoundControlBusMixPrivate::EditorActivatedMixes.RemoveAndCopyValue(this, EditorActivatedDevices))
	{
		AudioModulation::SoundControlBusMixPrivate::IterateModulationManagersWithDeviceId([this, &EditorActivatedDevices](Audio::FDeviceId InDeviceId, AudioModulation::FAudioModulationManager& OutModulation)
		{
			if (EditorActivatedDevices.Contains(InDeviceId))
			{
				OutModulation.DeactivateBusMix(*this);
			}
		});
	}
}

void USoundControlBusMix::OnActivatedOnDevice(Audio::FDeviceId InDeviceId) const
{
	if (AudioModulation::SoundControlBusMixPrivate::bIsEditorButtonActivation)
	{
		return;
	}

	TSet<Audio::FDeviceId>* const EditorActivatedDevices = AudioModulation::SoundControlBusMixPrivate::EditorActivatedMixes.Find(this);
	if (EditorActivatedDevices)
	{
		EditorActivatedDevices->Remove(InDeviceId);
		if (EditorActivatedDevices->IsEmpty())
		{
			AudioModulation::SoundControlBusMixPrivate::EditorActivatedMixes.Remove(this);
		}
	}
}
#endif // WITH_EDITOR

void USoundControlBusMix::SaveMixToProfile()
{
	const bool bSucceeded = AudioModulation::FProfileSerializer::Serialize(*this, ProfileIndex);
#if WITH_EDITOR
	if (bSucceeded)
	{
		FNotificationInfo Info(FText::Format(
			LOCTEXT("SoundControlBusMix_SaveSucceeded", "'Control Bus Mix '{0}' profile {1} saved successfully."),
			FText::FromName(GetFName()),
			FText::AsNumber(ProfileIndex)
		));
		Info.bFireAndForget = true;
		Info.ExpireDuration = 2.0f;
		Info.bUseThrobber = true;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // AudioModulation

