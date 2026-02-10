// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreActions/SubsonicAction_AudioComponent.h"
#include "IAudioModulation.h"
#include "SubsonicHandles.h"


namespace UE::Subsonic
{
	namespace AudioComponentPrivate
	{
		UAudioComponent* AddScopedComponent(const UE::Subsonic::FActionScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name)
		{
			UAudioComponent* Component = nullptr;
			if (USubsonicAudioComponentSubscriber* AudioComponentSubsystem = InKey.FindDeviceSubsystem<USubsonicAudioComponentSubscriber>())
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
						Component = AudioComponentSubsystem->AddComponent(InKey.ScopeHandle.Event.Collection, Name);
					}
					break;

					case ESubsonicExecutionScope::Event:
					{
						Component = AudioComponentSubsystem->AddComponent(InKey.ScopeHandle.Event, Name);
					}
					break;

					case ESubsonicExecutionScope::Action:
					{
						Component = AudioComponentSubsystem->AddComponent(InKey.ScopeHandle, Name);
					}
					break;
				}
			}

			return Component;
		}

		UAudioComponent* FindScopedComponent(const UE::Subsonic::FActionScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name)
		{
			UAudioComponent* Component = nullptr;
			if (USubsonicAudioComponentSubscriber* AudioComponentSubsystem = InKey.FindDeviceSubsystem<USubsonicAudioComponentSubscriber>())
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
						Component = AudioComponentSubsystem->FindComponent(InKey.ScopeHandle.Event.Collection, Name);
					}
					break;

					case ESubsonicExecutionScope::Event:
					{
						Component = AudioComponentSubsystem->FindComponent(InKey.ScopeHandle.Event, Name);
					}
					break;

					case ESubsonicExecutionScope::Action:
					{
						Component = AudioComponentSubsystem->FindComponent(InKey.ScopeHandle, Name);
					}
					break;
				}
			}

			return Component;
		}

		UAudioComponent* AccessComponent(const UE::Subsonic::FActionScopeKey& InKey, ESubsonicAudioComponentAccess Access, ESubsonicExecutionScope Scope, FName Name)
		{
			UAudioComponent* Component = nullptr;
			if (Access == ESubsonicAudioComponentAccess::Find || Access == ESubsonicAudioComponentAccess::FindOrAdd)
			{
				Component = FindScopedComponent(InKey, Scope, Name);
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
				Component = AddScopedComponent(InKey, Scope, Name);
			}

			return Component;
		}
	} // namespace AudioComponentPrivate

	void FSubsonicEventAction_AudioComponentModify::Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const
	{
		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(ScopeKey, Access, Scope, Name))
		{
			for (const TInstancedStruct<FSubsonicEventAction_AudioComponentModifierBase>& Modifier : Modifiers)
			{
				if (const FSubsonicEventAction_AudioComponentModifierBase* ModPtr = Modifier.GetPtr())
				{
					ModPtr->Execute(*AudioComponent);
				}
			}
		}
	}

	void FSubsonicEventAction_AudioComponentPlay::Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const
	{
		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(ScopeKey, Access, Scope, Name))
		{
			AudioComponent->SetSound(Sound);
			AudioComponent->Play();
		}
	}

	void FSubsonicEventAction_AudioComponentStop::Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const
	{
		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::FindScopedComponent(ScopeKey, Scope, Name))
		{
			AudioComponent->Stop();
		}
	}

	void FSubsonicEventAction_AudioComponentModifier_Play::Execute(UAudioComponent& AudioComponent) const
	{
		AudioComponent.Play(StartTime);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetAttenuation::Execute(UAudioComponent& AudioComponent) const
	{
		AudioComponent.SetAttenuationSettings(Attenuation);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetConcurrency::Execute(UAudioComponent& AudioComponent) const
	{
		AudioComponent.ConcurrencySet = Concurrency;
	}

	void FSubsonicEventAction_AudioComponentModifier_SetModulationRouting::Execute(UAudioComponent& AudioComponent) const
	{
		TSet<USoundModulatorBase*> ModulatorSet;
		Algo::Transform(Modulators, ModulatorSet, [](const TObjectPtr<USoundModulatorBase>& Modulator) { return Modulator.Get(); });
		AudioComponent.SetModulationRouting(ModulatorSet, Destination, RoutingMethod);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetSound::Execute(UAudioComponent& AudioComponent) const
	{
		AudioComponent.SetSound(Sound);
	}

	void FSubsonicEventAction_AudioComponentModifier_Stop::Execute(UAudioComponent& AudioComponent) const
	{
		AudioComponent.Stop();
	}
} // namespace UE::Subsonic