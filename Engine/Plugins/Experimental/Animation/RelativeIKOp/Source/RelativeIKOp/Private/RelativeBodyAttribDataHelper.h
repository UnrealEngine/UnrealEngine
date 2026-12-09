// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RelativeBodyAnimAttributes.h"
#include "RelativeBodyAnnotation.h"

class UAnimSequence;
class USkeletalMeshComponent;

class FRelativeBodyAttribDataLoader
{
public:
	/**
	 * Copies the annotation the source mesh's evaluated pose names (FRelativeBodyAnnotationRef), sampled at the pose's time in it. InOutCache spares
	 * the asset lookup while the pose names the same asset.
	 */
	static bool LoadAttribData(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, const USkeletalMeshComponent& SourceMeshComponent, FRelativeBodyAnnotationCache& InOutCache);

#if WITH_EDITOR
	/** Copies the annotation of Sequence sampled at FrameTime */
	static bool LoadAttribDataFromSequence(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, UAnimSequence* Sequence, float FrameTime);
#endif // WITH_EDITOR
};
