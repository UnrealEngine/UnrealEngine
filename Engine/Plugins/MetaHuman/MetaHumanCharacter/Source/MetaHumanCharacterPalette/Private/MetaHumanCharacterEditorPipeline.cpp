// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorPipeline.h"

#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterPipeline.h"

#include "Logging/StructuredLog.h"

#if WITH_EDITOR

TNotNull<const UMetaHumanCharacterPipeline*> UMetaHumanCharacterEditorPipeline::GetRuntimePipeline() const
{
	// The editor pipeline is assumed to be a direct subobject of the runtime pipeline.
	//
	// Pipelines with a different setup can override this function.

	return CastChecked<UMetaHumanCharacterPipeline>(GetOuter());
}

bool UMetaHumanCharacterEditorPipeline::CanMakePartFromAsset(FName SlotName, const FAssetData& Asset) const
{
	const UMetaHumanCharacterPipelineSpecification* PipelineSpec = GetRuntimePipeline()->GetSpecification();
	check(PipelineSpec);

	const FMetaHumanCharacterPipelineSlot* SlotSpec = PipelineSpec->Slots.Find(SlotName);
	if (!SlotSpec)
	{
		// Slot not found
		return false;
	}

	return SlotSpec->SupportsAsset(Asset);
}

#endif // WITH_EDITOR
