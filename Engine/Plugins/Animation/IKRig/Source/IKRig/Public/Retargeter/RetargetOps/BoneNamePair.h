// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "BoneNamePair.generated.h"

#define UE_API IKRIG_API

// A single source-to-target bone name pair
USTRUCT(BlueprintType)
struct FBoneNamePair
{
	GENERATED_BODY()

	// The SOURCE bone to map from
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Map")
	FName SourceBone = NAME_None;

	// The TARGET bone to map to
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Map")
	FName TargetBone = NAME_None;
};

#undef UE_API
