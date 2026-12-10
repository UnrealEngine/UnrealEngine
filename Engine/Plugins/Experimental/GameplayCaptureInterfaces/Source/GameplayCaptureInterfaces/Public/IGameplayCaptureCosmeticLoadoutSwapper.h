// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Features/IModularFeature.h"
#include "GameplayCaptureCosmeticLoadoutSlot.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/PrimaryAssetId.h"

class AActor;
class UMeshComponent;
class UWorld;
struct FAssetData;
struct FGameplayTag;

/**
 * Modular feature: lets cosmetic swaps change the loadout of one kind of recorded actor.
 *
 * For a supported actor, a loadout swapper says which loadout slots it can swap and which items fit them, which of the actor's parts a slot change
 * affects, and creates previews showing a given loadout to initialize the parts' new sections from.
 *
 * Parts are named by keys that the recorded actor and the previews share, since their components rarely share names. Include a key for
 * every component another part can attach to, so that a swap can carry over where a preview attaches each part.
 *
 * Implemented by game editor modules for each kind of actor whose loadout they can swap. Editor only: nothing uses it at runtime.
 */
class IGameplayCaptureCosmeticLoadoutSwapper : public IModularFeature
{
public:
	/**
	 * A temporary actor showing one loadout, which a cosmetic swap initializes parts' new sections from. Created by CreateLoadoutPreview, which
	 * has already loaded the loadout's items.
	 */
	class ILoadoutPreview
	{
	public:
		virtual ~ILoadoutPreview() = default;

		/** Spawns the preview into InWorld at InLocation and starts applying its loadout. Returns false with OutError set to why, for the user, if it could not. */
		virtual bool Spawn(UWorld& InWorld, const FVector& InLocation, FText& OutError) = 0;

		/** Advances applying the loadout. Called regularly until HasAppliedItems() is true or GetError() is set. */
		virtual void Tick() { }

		/**
		 * True once every item has finished applying. The swap then waits for the actor's skin weight profiles and streamed mesh LODs, which a
		 * cosmetic section records, so this need not.
		 */
		virtual bool HasAppliedItems() const = 0;

		/** Why applying the loadout failed, for the user, such as an item that never finished applying, or empty text. */
		virtual FText GetError() const = 0;

		/** The spawned actor, or null before Spawn() or once destroyed. */
		virtual AActor* GetActor() const = 0;

		/** The preview's component for part InPartKey (see GetPartKey), or null if it has none, in which case a swap keeps the part's recorded sections. */
		virtual UMeshComponent* GetPartComponent(FName InPartKey) const = 0;

		/** Destroys the spawned actor, stopping any loading in progress. */
		virtual void Destroy() = 0;
	};

	virtual ~IGameplayCaptureCosmeticLoadoutSwapper() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCaptureCosmeticLoadoutSwapper");
		return Name;
	}

	/** True if this swapper can swap InActor's loadout. InActor is the recorded actor, as Sequencer spawns it. */
	virtual bool CanSwap(const AActor& InActor) const = 0;

	/** The slots this swapper can swap. */
	virtual TArray<FGameplayTag> GetSwappableSlots() const = 0;

	/** The primary asset type of the items InSlotTag holds, for one of GetSwappableSlots. */
	virtual FPrimaryAssetType GetSlotItemType(const FGameplayTag& InSlotTag) const = 0;

	/** True if a swap may empty InSlotTag, one of GetSwappableSlots. False for a slot every loadout needs. */
	virtual bool CanEmptySlot(const FGameplayTag& InSlotTag) const
	{
		return true;
	}

	/**
	 * True if InItem, an item of InRecordedSlot's item type, may replace the item in InRecordedSlot. Use it to reject items that the actor's
	 * other recorded data does not fit, such as animation recorded for an item held a different way. Item pickers call it for every item they
	 * list, so it must not load InItem.
	 */
	virtual bool CanReplaceItem(const FGameplayCaptureCosmeticLoadoutSlot& InRecordedSlot, const FAssetData& InItem) const
	{
		return true;
	}

	/** True if a preview can show InLoadout. Otherwise returns false with OutError set to why, for the user. */
	virtual bool ValidateLoadout(TConstArrayView<FGameplayCaptureCosmeticLoadoutSlot> InLoadout, FText& OutError) const
	{
		return true;
	}

	/** Every part key this swapper uses. */
	virtual TArray<FName> GetPartKeys() const = 0;

	/** The part key of InComponent, a component of the recorded actor, or NAME_None if it is not a part. */
	virtual FName GetPartKey(const UMeshComponent& InComponent) const = 0;

	/**
	 * The parts that a loadout change from InOldSlot to InNewLoadout, the whole loadout after the change, can change. These are the parts
	 * whose sections a swap replaces. Include a part the change only reshapes, such as one fitted to the new item.
	 */
	virtual TSet<FName> GetPartsChangedBySlotChange(const FGameplayCaptureCosmeticLoadoutSlot& InOldSlot, TConstArrayView<FGameplayCaptureCosmeticLoadoutSlot> InNewLoadout) const = 0;

	/** Loads InLoadout's items and returns a preview that can show them, or null with OutError set to why, for the user, if one cannot be loaded. */
	virtual TSharedPtr<ILoadoutPreview> CreateLoadoutPreview(TArray<FGameplayCaptureCosmeticLoadoutSlot> InLoadout, FText& OutError) const = 0;
};
