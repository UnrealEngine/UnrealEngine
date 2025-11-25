// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCollectionPipeline.h"

bool UMetaHumanCollectionPipeline::AreSlotSelectionsAllowed(
	TNotNull<const UMetaHumanCollection*> Collection,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	TArrayView<const FMetaHumanPipelineSlotSelection> SlotSelections,
	FText& OutDisallowedReason) const
{
	// TODO: This should call AreSlotSelectionsAllowed on item pipelines

	// By default all selections are allowed
	OutDisallowedReason = FText();
	return true;
}

const UMetaHumanItemPipeline* UMetaHumanCollectionPipeline::GetFallbackItemPipelineForAssetType(const TSoftClassPtr<UObject>& InAssetClass) const
{
	return nullptr;
}
