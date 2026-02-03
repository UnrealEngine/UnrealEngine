// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreActions/SubsonicAction_AudioComponent.h"
#include "IAudioModulation.h"
#include "SubsonicHandles.h"


namespace UE::Subsonic
{
	namespace AudioComponentPrivate
	{
		UAudioComponent* AddScopedComponent(const UE::Subsonic::FActionHandle& InHandle, ESubsonicExecutionScope Scope, FName Name)
		{
			UAudioComponent* Component = nullptr;
			if (USubsonicAudioComponentSubsystem* AudioComponentSubsystem = InHandle.Event.Collection.FindDeviceSubsystem<USubsonicAudioComponentSubsystem>())
			{
				switch (Scope)
				{
					case ESubsonicExecutionScope::Global:
					{
						Component = AudioComponentSubsystem->AddComponent(Name);
					}
					break;

					case ESubsonicExecutionScope::Collection:
					{
						Component = AudioComponentSubsystem->AddComponent(InHandle.Event.Collection, Name);
					}
					break;

					case ESubsonicExecutionScope::Event:
					{
						Component = AudioComponentSubsystem->AddComponent(InHandle.Event, Name);
					}
					break;

					case ESubsonicExecutionScope::Action:
					{
						Component = AudioComponentSubsystem->AddComponent(InHandle, Name);
					}
					break;
				}
			}

			return Component;
		}

		UAudioComponent* FindScopedComponent(const UE::Subsonic::FActionHandle& InHandle, ESubsonicExecutionScope Scope, FName Name)
		{
			using namespace UE::Subsonic;

			UAudioComponent* Component = nullptr;
			if (USubsonicAudioComponentSubsystem* AudioComponentSubsystem = InHandle.Event.Collection.FindDeviceSubsystem<USubsonicAudioComponentSubsystem>())
			{
				switch (Scope)
					{
					case ESubsonicExecutionScope::Global:
					{
						Component = AudioComponentSubsystem->FindComponent(Name);
					}
					break;

					case ESubsonicExecutionScope::Collection:
					{
						Component = AudioComponentSubsystem->FindComponent(InHandle.Event.Collection, Name);
					}
					break;

					case ESubsonicExecutionScope::Event:
					{
						Component = AudioComponentSubsystem->FindComponent(InHandle.Event, Name);
					}
					break;

					case ESubsonicExecutionScope::Action:
					{
						Component = AudioComponentSubsystem->FindComponent(InHandle, Name);
					}
					break;
				}
			}

			return Component;
		}

		UAudioComponent* AccessComponent(const UE::Subsonic::FActionHandle& InHandle, ESubsonicAudioComponentAccess Access, ESubsonicExecutionScope Scope, FName Name)
		{
			UAudioComponent* Component = nullptr;
			if (Access == ESubsonicAudioComponentAccess::Find || Access == ESubsonicAudioComponentAccess::FindOrAdd)
			{
				Component = FindScopedComponent(InHandle, Scope, Name);
			}

			bool bAddNewComponent = Access == ESubsonicAudioComponentAccess::Add;
			if (Access == ESubsonicAudioComponentAccess::FindOrAdd)
			{
				// Didn't find an existing component above, so attempt
				// to make one if set to find or add even if access not set to 'Add'.
				if (!Component)
				{
					bAddNewComponent = true;
				}
			}

			if (bAddNewComponent)
			{
				Component = AddScopedComponent(InHandle, Scope, Name);
			}

			return Component;
		}
	} // namespace AudioComponentPrivate
}

void FSubsonicEventAction_AudioComponentModify::Execute(const UE::Subsonic::FActionHandle& InHandle) const
{
	using namespace UE::Subsonic;

	if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InHandle, Access, Scope, Name))
	{
		for (const TInstancedStruct<FSubsonicEventAction_AudioComponentModifierBase>& Modifier : Modifiers)
		{
			if (const FSubsonicEventAction_AudioComponentModifierBase* ModPtr = Modifier.GetPtr())
			{
				ModPtr->Execute(InHandle, *AudioComponent);
			}
		}
	}
}

void FSubsonicEventAction_AudioComponentPlay::Execute(const UE::Subsonic::FActionHandle& InHandle) const
{
	using namespace UE::Subsonic;

	if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InHandle, Access, Scope, Name))
	{
		AudioComponent->SetSound(Sound);
		AudioComponent->Play();
	}
}

void FSubsonicEventAction_AudioComponentStop::Execute(const UE::Subsonic::FActionHandle& InHandle) const
{
	using namespace UE::Subsonic;

	if (UAudioComponent* AudioComponent = AudioComponentPrivate::FindScopedComponent(InHandle, Scope, Name))
	{
		AudioComponent->Stop();
	}
}

void FSubsonicEventAction_AudioComponentModifier_Play::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	AudioComponent.Play(StartTime);
}


void FSubsonicEventAction_AudioComponentModifier_SetAttenuation::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	AudioComponent.SetAttenuationSettings(Attenuation);
}

void FSubsonicEventAction_AudioComponentModifier_SetConcurrency::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	AudioComponent.ConcurrencySet = Concurrency;
}

void FSubsonicEventAction_AudioComponentModifier_SetModulationRouting::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	TSet<USoundModulatorBase*> ModulatorSet;
	Algo::Transform(Modulators, ModulatorSet, [](const TObjectPtr<USoundModulatorBase>& Modulator) { return Modulator.Get(); });
	AudioComponent.SetModulationRouting(ModulatorSet, Destination, RoutingMethod);
}

void FSubsonicEventAction_AudioComponentModifier_SetSound::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	AudioComponent.SetSound(Sound);
}

void FSubsonicEventAction_AudioComponentModifier_Stop::Execute(const UE::Subsonic::FActionHandle& InHandle, UAudioComponent& AudioComponent) const
{
	AudioComponent.Stop();
}