// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "StandardDataStores/SubsonicActiveSoundDataStore.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic::ActiveSoundPrivate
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
		if (USubsonicActiveSoundDataStore* ActiveSoundDataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(InKey))
		{
			return ActiveSoundDataStore->FindComponent(InKey, Name);
		}

		return nullptr;
	}

	UAudioComponent* AccessComponent(const Core::FSubsonicExecutor& InExecutor, ESubsonicActiveSoundAccess Access, FName Name)
	{
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicActiveSoundDataStore* ActiveSoundDataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(ScopeKey);
		if (!ActiveSoundDataStore)
		{
			return nullptr;
		}

		if (Access == ESubsonicActiveSoundAccess::Find || Access == ESubsonicActiveSoundAccess::FindOrAdd)
		{
			if (UAudioComponent* Component = ActiveSoundDataStore->FindComponent(ScopeKey, Name))
			{
				return Component;
			}

			if (Access == ESubsonicActiveSoundAccess::Find)
			{
				return nullptr;
			}
		}

		// The new component follows the executor's parent.
		USceneComponent* AttachParent = FindAttachParent(InExecutor.GetParent());

		// The owning actor is both the new component's outer and what makes it registerable.
		// Without one the component is created against the data store and stays a 2D sound.
		AActor* AttachOwner = AttachParent ? AttachParent->GetOwner() : nullptr;
		UAudioComponent* Component = ActiveSoundDataStore->AddComponent(AttachOwner, ScopeKey, Name);
		if (Component && AttachOwner)
		{
			// SetupAttachment before RegisterComponent: the component is freshly created and
			// unregistered, and registration is what propagates the parent transform onto it.
			Component->SetupAttachment(AttachParent);
			Component->RegisterComponent();
		}

		return Component;
	}
} // namespace UE::Subsonic::ActiveSoundPrivate

namespace UE::Subsonic
{
	void FSubsonicEventAction_ActiveSoundModifierActionBase::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		const FSubsonicEventAction_ActiveSoundModifierBase* Modifier = GetModifier();
		if (!Modifier)
		{
			return;
		}

		// With no handle the action addresses nothing: NAME_None would key one component that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifierActionBase, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (UAudioComponent* AudioComponent = ActiveSoundPrivate::AccessComponent(InExecutor, Access, HandleName))
		{
			// Path prefix matches the embedded member name so a binding authored on an inner
			// field resolves against the same "Modifier.<Field>" path the editor produces.
			static const FName ModifierPathPrefix = TEXT("Modifier");
			const FActiveSoundModifierContext ModifierContext(*this, ModifierPathPrefix, InContext);
			Modifier->Execute(InExecutor, *AudioComponent, ModifierContext);
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_ActiveSoundModifierActionBase::GetEditorIcon() const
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
