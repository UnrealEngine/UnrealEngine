// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanGeometryRemovalTypes.h"
#include "MetaHumanPaletteItemKey.h"

class USkeletalMesh;
class USkeleton;

namespace UE::MetaHuman::CrowdBodyMerge
{
	static constexpr uint8 UnclaimedSlotIndex = MAX_uint8;

	/** Data for a single outfit item within a slot, including its per-body meshes and face map. */
	struct FSlotItemData
	{
		/** Map from body item key to the fitted outfit mesh for this item. */
		TMap<FMetaHumanPaletteItemKey, USkeletalMesh*> BodyToOutfitMeshMap;

		/** The body hidden face map image for this outfit item (CPU-side). */
		GeometryRemoval::FHiddenFaceMapImage BodyHiddenFaceMapImage;

		/** Whether this item has a valid body hidden face map. */
		bool bHasValidFaceMap = false;
	};

	/** Data for a single clothing slot (virtual slot), which may contain multiple outfit items. */
	struct FSlotData
	{
		/** The virtual slot name (e.g. "Top Garment"). */
		FName VirtualSlotName;

		/** All outfit items that belong to this slot. */
		TArray<FSlotItemData> Items;

		/** Max bone weight observed per bone name for vertices owned by this slot. */
		TMap<FName, float> MaxBoneWeights;

		/** Color used for debug visualization of this slot. */
		FLinearColor SlotColor = FLinearColor::White;
	};

	/**
	 * Merges body geometry onto fitted outfit meshes so that visible parts of the body
	 * (arms, hands, etc.) are rendered as part of the clothing mesh instead of a separate body mesh.
	 *
	 * @param BodyMeshes       Map from body item key to the body USkeletalMesh.
	 * @param Slots            Array of slot data (one per virtual slot with face maps). Modified in place.
	 * @param TargetSkeleton   The shared skeleton all meshes have been rebound to.
	 * @param DebugImagePath   If non-empty and the debug cvar is enabled, writes a debug PNG of the
	 *                         ownership bitmap to this path.
	 */
	void MergeBodyOntoOutfits(
		const TMap<FMetaHumanPaletteItemKey, USkeletalMesh*>& BodyMeshes,
		TArray<FSlotData>& Slots,
		const USkeleton* TargetSkeleton,
		const FString& DebugImagePath = FString());

} // namespace UE::MetaHuman::CrowdBodyMerge
