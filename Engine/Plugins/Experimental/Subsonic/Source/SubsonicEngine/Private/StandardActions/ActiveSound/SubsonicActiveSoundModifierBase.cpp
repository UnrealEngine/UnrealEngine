// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "StandardDataStores/SubsonicActiveSoundDataStore.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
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

	// Returns the actor InParent is or belongs to, which owns the sounds an executor under it plays, or null when
	// InParent is no actor and belongs to none. A component belongs to its owner, any other object to the actor it is
	// outered to. Independent of FindAttachParent: an actor with no root component still owns its sounds.
	AActor* FindOwner(UObject* InParent)
	{
		if (AActor* Actor = Cast<AActor>(InParent))
		{
			return Actor;
		}

		if (const UActorComponent* ActorComponent = Cast<UActorComponent>(InParent))
		{
			return ActorComponent->GetOwner();
		}

		return InParent ? InParent->GetTypedOuter<AActor>() : nullptr;
	}

	TSharedPtr<FSubsonicActiveSoundInstance> FindActiveSound(const Core::FExecutorScopeKey& InKey, FName Name)
	{
		if (USubsonicActiveSoundDataStore* ActiveSoundDataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(InKey))
		{
			return ActiveSoundDataStore->FindActiveSound(InKey, Name);
		}

		return nullptr;
	}

	TSharedPtr<FSubsonicActiveSoundInstance> AccessActiveSound(const Core::FSubsonicExecutor& InExecutor, ESubsonicActiveSoundAccess Access, FName Name)
	{
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicActiveSoundDataStore* ActiveSoundDataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(ScopeKey);
		if (!ActiveSoundDataStore)
		{
			return nullptr;
		}

		if (Access == ESubsonicActiveSoundAccess::Find || Access == ESubsonicActiveSoundAccess::FindOrAdd)
		{
			if (TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundDataStore->FindActiveSound(ScopeKey, Name))
			{
				return ActiveSound;
			}

			if (Access == ESubsonicActiveSoundAccess::Find)
			{
				return nullptr;
			}
		}

		// The new sound follows the executor's parent, in its world, and reports the parent's actor as its owner. A parent
		// with no transform leaves it with no position but still in its world, whose audio rules then apply (a widget's,
		// say), and one with no world leaves it a 2D sound with no world.
		UObject* Parent = InExecutor.GetParent();
		USceneComponent* TransformSource = FindAttachParent(Parent);
		AActor* Owner = FindOwner(Parent);
		UWorld* World = TransformSource ? TransformSource->GetWorld() : (Parent ? Parent->GetWorld() : nullptr);
		return ActiveSoundDataStore->AddActiveSound(ScopeKey, Name, World, TransformSource, Owner);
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

		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifierActionBase, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::AccessActiveSound(InExecutor, Access, HandleName))
		{
			// Path prefix matches the embedded member name so a binding authored on an inner
			// field resolves against the same "Modifier.<Field>" path the editor produces.
			static const FName ModifierPathPrefix = TEXT("Modifier");
			const FActiveSoundModifierContext ModifierContext(*this, ModifierPathPrefix, InContext);
			Modifier->Execute(InExecutor, *ActiveSound, ModifierContext);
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
