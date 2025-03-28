// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorPipeline.h"

#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterPipeline.h"

#include "Logging/StructuredLog.h"

#if WITH_EDITOR

bool UMetaHumanCharacterEditorPipeline::CanMakePartFromAsset(FName SlotName, const FAssetData& Asset) const
{
	const FMetaHumanCharacterPipelineSlot* SlotSpec = GetRuntimeCharacterPipeline()->GetSpecification()->Slots.Find(SlotName);

	if (!SlotSpec)
	{
		// Slot not found
		return false;
	}

	return SlotSpec->SupportsAsset(Asset);
}

#endif // WITH_EDITOR
