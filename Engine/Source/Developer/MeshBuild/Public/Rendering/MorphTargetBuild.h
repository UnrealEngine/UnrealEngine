// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "RHIShaderPlatform.h"

class ITargetPlatform;
struct FMorphTargetDelta;
struct FMorphTargetLODModel;
struct FSkelMeshSection;

#define UE_API MESHBUILD_API

/** What building morph target data needs from the imported sections and the cook target. What games need too is in MorphTargetVertexInfoBuffers.h. */
namespace UE::MorphTargetBuild
{
	/** Fills OutModel from unfiltered morph deltas, computing affected sections and sorting by SourceIdx. Deltas may point at OutModel.Vertices. */
	UE_API void PopulateDeltas(
		FMorphTargetLODModel& OutModel,
		TConstArrayView<FMorphTargetDelta> Deltas,
		TConstArrayView<FSkelMeshSection> Sections,
		bool bCompareNormal = false,
		bool bGeneratedByReductionSetting = false,
		float PositionThreshold = UE_THRESH_POINTS_ARE_NEAR);

	/** Returns true when Platform cooks mobile shaders or configures CPU-only morph evaluation (r.MorphTarget.Mode=0 / bUseGPUMorphTargets=false). */
	UE_API bool DoesCookTargetRequireCPUMorphTangents(const ITargetPlatform& Platform);

	/** Selects the morph shader platform targeted when cooking for Platform, preferring a GPU-morph-capable format when available. */
	UE_API EShaderPlatform GetCookTargetMorphShaderPlatform(const ITargetPlatform& Platform);
}

#undef UE_API

#endif // WITH_EDITOR
