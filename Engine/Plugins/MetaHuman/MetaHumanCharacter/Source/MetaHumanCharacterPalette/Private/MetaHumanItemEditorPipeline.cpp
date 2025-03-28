// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanItemPipeline.h"

#if WITH_EDITOR

TNotNull<const UMetaHumanItemPipeline*> UMetaHumanItemEditorPipeline::GetRuntimePipeline() const
{
	// The editor pipeline is assumed to be a direct subobject of the runtime pipeline.
	//
	// Pipelines with a different setup can override this function.

	return CastChecked<UMetaHumanItemPipeline>(GetOuter());
}

TNotNull<const UMetaHumanCharacterPipeline*> UMetaHumanItemEditorPipeline::GetRuntimeCharacterPipeline() const
{
	return GetRuntimePipeline();
}

TSharedRef<FMetaHumanCharacterPaletteItem> UMetaHumanItemEditorPipeline::MakePartFromAsset(FName SlotName, const FAssetData& Asset, UObject* OuterForWardrobeItem) const
{
	// This pipeline doesn't support making parts
	unimplemented();

	// Return a null item to satisfy the function signature
	return MakeShared<FMetaHumanCharacterPaletteItem>();
}

#endif // WITH_EDITOR
