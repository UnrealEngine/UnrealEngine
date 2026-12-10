// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Features/IModularFeature.h"
#include "GameplayCaptureCosmeticLoadoutSlot.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class AActor;
class UMeshComponent;
struct FGameplayTag;

/**
 * Modular feature: supplies the cosmetic loadout of the actors it supports, for the Cosmetic Loadout track recorder.
 *
 * For a supported actor, a source reads the item and styles in each loadout slot, says which mesh components a change to a slot can affect,
 * and reports when the actor finishes applying a loadout change. In the editor, it can also give slots user-facing names.
 *
 * Implemented by game modules for each kind of actor whose loadout they can read.
 */
class IGameplayCaptureCosmeticLoadoutSource : public IModularFeature
{
public:
	/** Returned by SubscribeToLoadoutApplied. Destroying it unsubscribes, so sources subclass it to hold what unsubscribing needs. */
	class FAppliedSubscription
	{
	public:
		virtual ~FAppliedSubscription() = default;
	};

	virtual ~IGameplayCaptureCosmeticLoadoutSource() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCaptureCosmeticLoadoutSource");
		return Name;
	}

	/** True if this source can read InActor's loadout. */
	virtual bool CanReadLoadout(const AActor& InActor) const = 0;

	/** Returns the loadout data for each one of InActor's loadout slots, including empty ones, or an empty array until InActor's loadout has been applied. */
	virtual TArray<FGameplayCaptureCosmeticLoadoutSlot> ReadLoadout(const AActor& InActor) const = 0;

	/** Returns all of InActor's mesh components that will be modified as a result of a loadout change from InOldSlot to InNewLoadout. */
	virtual TArray<UMeshComponent*> GetComponentsChangedBySlotChange(
		const AActor& InActor,
		const FGameplayCaptureCosmeticLoadoutSlot& InOldSlot,
		TConstArrayView<FGameplayCaptureCosmeticLoadoutSlot> InNewLoadout) const = 0;

	/**
	 * Subscribe to an implementation specific signal that a loadout change has finished, calling InOnApplied each time that signal is sent.
	 * Returns a subscription object that unsubscribes itself once it is destroyed, or nullptr if the source has no such signal to provide.
	 */
	virtual TUniquePtr<FAppliedSubscription> SubscribeToLoadoutApplied(AActor& InActor, TFunction<void()> InOnApplied) const = 0;

#if WITH_EDITORONLY_DATA
	/** The slot's name as players know it, or empty for a slot this source does not name. */
	virtual FText GetSlotDisplayName(const FGameplayTag& InSlotTag) const
	{
		return FText::GetEmpty();
	}
#endif
};
