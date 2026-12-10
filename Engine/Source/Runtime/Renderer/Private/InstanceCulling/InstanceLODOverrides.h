// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "ScenePrimitiveDataRenderer.h"
#include "SceneUniformBuffer.h"
#include "ShaderParameterMacros.h"

class FScene;

/** Scene.InstanceLODOverrides: a state word and a state index per GPU scene instance, interleaved (InstanceLODOverride.ush). */
BEGIN_SHADER_PARAMETER_STRUCT(FInstanceLODOverrideParameters, RENDERER_API)
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, InstanceStates)
	SHADER_PARAMETER(uint32, NumInstanceStates)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FInstanceLODOverrideParameters, InstanceLODOverrides, RENDERER_API)

namespace UE::InstanceLODOverrides
{
	void GetDefaultParameters(FInstanceLODOverrideParameters& OutParameters, FRDGBuilder& GraphBuilder);

	/** Inclusive LOD index range (lower index = more detail); empty (the default) when the primitive has no per-instance LODs. */
	struct FRange
	{
		uint8 Min = MAX_uint8;
		uint8 Max = 0;

		bool IsEmpty() const
		{
			return Min > Max;
		}

		/** Passes without instance culling draw every instance of a mesh batch: they get one LOD of a primitive with per-instance LODs. */
		bool IsDrawnWithoutInstanceCulling(int32 LODIndex) const
		{
			return IsEmpty() || LODIndex == int32(Min);
		}
	};

	/** A read view of the primitives' LOD ranges; empty when the scene has no producer. */
	struct FOverrides
	{
		FScenePrimitiveData::TReadViewDirect<FRange> LODRanges;

		FRange GetRange(SceneData::FPrimitiveId ScenePrimitiveId) const
		{
			return LODRanges.IsValid() ? LODRanges[ScenePrimitiveId] : FRange();
		}
	};

	FOverrides Get(const FScene& Scene);

	void DeclareReadAccess(const FScene& Scene, SceneData::FParameters& Parameters);

	FRDGBufferUAVRef GetInstancesInViewUAV(FRDGBuilder& GraphBuilder, const FScene* Scene);

	/** Shaders reading the states; compiled out on platforms where no primitive can have per-instance LODs. */
	void ModifyCompilationEnvironment(EShaderPlatform Platform, FShaderCompilerEnvironment& OutEnvironment);

	FInstanceLODOverrideParameters GetParameters(FRDGBuilder& GraphBuilder, const FScene* Scene);
}
