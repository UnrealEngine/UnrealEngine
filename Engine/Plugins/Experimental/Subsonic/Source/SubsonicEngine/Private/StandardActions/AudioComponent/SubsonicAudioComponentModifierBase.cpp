// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "Components/AudioComponent.h"
#include "StandardEventSubscribers/AudioComponentEventSubscriber.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic::AudioComponentPrivate
{
	UAudioComponent* AddScopedComponent(const Core::FExecutorScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name)
	{
		UAudioComponent* Component = nullptr;
		if (USubsonicAudioComponentSubscriber* AudioComponentSubscriber = FindDeviceSubsystem<USubsonicAudioComponentSubscriber>(InKey))
		{
			switch (Scope)
			{
				case ESubsonicExecutionScope::Global:
				{
					Component = AudioComponentSubscriber->AddComponent(Name);
				}
				break;

				case ESubsonicExecutionScope::Executor:
				{
					Component = AudioComponentSubscriber->AddComponent(InKey, Name);
				}
				break;
			}
		}

		return Component;
	}

	UAudioComponent* FindScopedComponent(const Core::FExecutorScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name)
	{
		UAudioComponent* Component = nullptr;
		if (USubsonicAudioComponentSubscriber* AudioComponentSubscriber = FindDeviceSubsystem<USubsonicAudioComponentSubscriber>(InKey))
		{
			switch (Scope)
			{
				case ESubsonicExecutionScope::Global:
				{
					Component = AudioComponentSubscriber->FindComponent(Name);
				}
				break;

				case ESubsonicExecutionScope::Executor:
				{
					Component = AudioComponentSubscriber->FindComponent(InKey, Name);
				}
				break;
			}
		}

		return Component;
	}

	UAudioComponent* AccessComponent(const Core::FExecutorScopeKey& InKey, ESubsonicAudioComponentAccess Access, ESubsonicExecutionScope Scope, FName Name)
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
} // namespace UE::Subsonic::AudioComponentPrivate

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifierActionBase::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		const FSubsonicEventAction_AudioComponentModifierBase* Modifier = GetModifier();
		if (!Modifier)
		{
			return;
		}

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(ScopeKey, Access, Scope, Name))
		{
			// Path prefix matches the embedded member name so a binding authored on an inner
			// field resolves against the same "Modifier.<Field>" path the editor produces.
			static const FName ModifierPathPrefix = TEXT("Modifier");
			const FAudioComponentModifierContext ModifierContext(*this, ModifierPathPrefix, InContext);
			Modifier->Execute(InExecutor, *AudioComponent, ModifierContext);
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_AudioComponentModifierActionBase::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentModifierActionBase::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
