// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "StandardDataStores/SubsonicAudioComponentDataStore.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic::AudioComponentPrivate
{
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

	UAudioComponent* FindComponent(const Core::FExecutorScopeKey& InKey, FName Name)
	{
		if (USubsonicAudioComponentDataStore* AudioComponentDataStore = FindDeviceSubsystem<USubsonicAudioComponentDataStore>(InKey))
		{
			return AudioComponentDataStore->FindComponent(InKey, Name);
		}

		return nullptr;
	}

	UAudioComponent* AccessComponent(const Core::FSubsonicExecutor& InExecutor, ESubsonicAudioComponentAccess Access, FName Name)
	{
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicAudioComponentDataStore* AudioComponentDataStore = FindDeviceSubsystem<USubsonicAudioComponentDataStore>(ScopeKey);
		if (!AudioComponentDataStore)
		{
			return nullptr;
		}

		if (Access == ESubsonicAudioComponentAccess::Find || Access == ESubsonicAudioComponentAccess::FindOrAdd)
		{
			if (UAudioComponent* Component = AudioComponentDataStore->FindComponent(ScopeKey, Name))
			{
				return Component;
			}

			if (Access == ESubsonicAudioComponentAccess::Find)
			{
				return nullptr;
			}
		}

		// The new component follows the executor's parent.
		USceneComponent* AttachParent = FindAttachParent(InExecutor.GetParent());

		// The owning actor is both the new component's outer and what makes it registerable.
		// Without one the component is created against the data store and stays a 2D sound.
		AActor* AttachOwner = AttachParent ? AttachParent->GetOwner() : nullptr;
		UAudioComponent* Component = AudioComponentDataStore->AddComponent(AttachOwner, ScopeKey, Name);
		if (Component && AttachOwner)
		{
			// SetupAttachment before RegisterComponent: the component is freshly created and
			// unregistered, and registration is what propagates the parent transform onto it.
			Component->SetupAttachment(AttachParent);
			Component->RegisterComponent();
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

		// With no handle the action addresses nothing: NAME_None would key one component that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifierActionBase, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, HandleName))
		{
			// Path prefix matches the embedded member name so a binding authored on an inner
			// field resolves against the same "Modifier.<Field>" path the editor produces.
			static const FName ModifierPathPrefix = TEXT("Modifier");
			const FAudioComponentModifierContext ModifierContext(*this, ModifierPathPrefix, InContext);
			Modifier->Execute(InExecutor, *AudioComponent, ModifierContext);
		}
	}

#if WITH_EDITOR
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
