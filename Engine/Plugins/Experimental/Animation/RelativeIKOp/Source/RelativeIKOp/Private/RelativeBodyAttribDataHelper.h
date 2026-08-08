// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RelativeBodyAnimAttributes.h"

#if WITH_EDITOR
#include "Animation/AnimSequence.h"
#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#endif // WITH_EDITOR

class UAnimSequence;
class USkeletalMeshComponent;

class FRelativeBodyAttribDataLoader
{
public:
	static bool LoadAttribData(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, const USkeletalMeshComponent& SourceMeshComponent);
	
#if WITH_EDITOR
	static bool LoadAttribDataFromSequence(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, UAnimSequence* Sequence, float FrameTime);
#endif // WITH_EDITOR
};
