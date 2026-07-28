// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "StandardEventSubscribers/AudioComponentEventSubscriber.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic::AudioComponentPrivate
{
	UAudioComponent* AddScopedComponent(UObject* Parent, const Core::FExecutorScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name)
	{
		UAudioComponent* Component = nullptr;
		if (USubsonicAudioComponentSubscriber* AudioComponentSubscriber = FindDeviceSubsystem<USubsonicAudioComponentSubscriber>(InKey))
		{
			switch (Scope)
			{
				case ESubsonicExecutionScope::Global:
				{
					Component = AudioComponentSubscriber->AddComponent(Parent, Name);
				}
				break;

				case ESubsonicExecutionScope::Executor:
				{
					Component = AudioComponentSubscriber->AddComponent(Parent, InKey, Name);
				}
				break;
			}
		}

		return Component;
	}

	// Returns the scene component that carries InParent's world transform, or null when InParent
	// has none. Executor parents are arbitrary UObjects, so only spatially meaningful types resolve.
	USceneComponent* FindAttachParent(UObject* InParent)
	{
		if (USceneComponent* SceneComponent = Cast<USceneComponent>(InParent))
		{
			return SceneComponent;
		}

		if (const AActor* Actor = Cast<AActor>(InParent))
		{
			return Actor->GetRootComponent();
		}

		if (const UActorComponent* ActorComponent = Cast<UActorComponent>(InParent))
		{
			const AActor* Owner = ActorComponent->GetOwner();
			return Owner ? Owner->GetRootComponent() : nullptr;
		}

		return nullptr;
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

	UAudioComponent* AccessComponent(const Core::FSubsonicExecutor& InExecutor, ESubsonicAudioComponentAccess Access, ESubsonicExecutionScope Scope, FName Name)
	{
		UAudioComponent* Component = nullptr;
		const Core::FExecutorScopeKey ScopeKey(InExecutor);

		if (Access == ESubsonicAudioComponentAccess::Find || Access == ESubsonicAudioComponentAccess::FindOrAdd)
		{
			Component = FindScopedComponent(ScopeKey, Scope, Name);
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
			// Only an executor-scoped component follows the executor's parent. A global component is
			// addressed by name from any executor and outlives all of them, so owning it with one
			// executor's actor would tie shared playback to that actor's lifetime.
			USceneComponent* AttachParent = nullptr;
			if (Scope == ESubsonicExecutionScope::Executor)
			{
				AttachParent = FindAttachParent(InExecutor.GetParent());
			}

			// The owning actor is both the new component's outer and what makes it registerable.
			// Without one the component is created against the subscriber and stays a 2D sound.
			AActor* AttachOwner = AttachParent ? AttachParent->GetOwner() : nullptr;
			Component = AddScopedComponent(AttachOwner, ScopeKey, Scope, Name);
			if (Component && AttachOwner)
			{
				// SetupAttachment before RegisterComponent: the component is freshly created and
				// unregistered, and registration is what propagates the parent transform onto it.
				Component->SetupAttachment(AttachParent);
				Component->RegisterComponent();
			}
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

		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, Scope, Name))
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
