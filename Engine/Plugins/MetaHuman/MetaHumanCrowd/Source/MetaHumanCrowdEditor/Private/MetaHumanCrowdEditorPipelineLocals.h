// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"
#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"
#include "MetaHumanPaletteItemKey.h"

#include "MetaHumanCrowdEditorPipelineLocals.generated.h"

class UMetaHumanCharacter;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdEditorPipelineLocals
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget> OutfitFitTargets;

	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomFitTarget> HeadGroomFitTargets;
};
