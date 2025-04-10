// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanItemPipeline.h"

#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"

#if WITH_EDITOR

void UMetaHumanItemEditorPipeline::BuildItemSynchronous(
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FInstancedStruct& BuildInput,
	FMetaHumanPaletteBuildCacheEntry& BuildCache,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedObjects,
	FInstancedStruct& OutBuildOutput) const
{
	FSharedEventRef Event;

	BuildItem(
		WardrobeItem,
		BuildInput,
		BuildCache,
		Quality,
		TargetPlatform,
		OuterForGeneratedObjects,
		FOnBuildComplete::CreateLambda(
			[&OutBuildOutput, Event](FInstancedStruct&& BuildOutput)
			{
				OutBuildOutput = MoveTemp(BuildOutput);
				Event->Trigger();
			}));

	Event->Wait();
}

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

#endif // WITH_EDITOR
