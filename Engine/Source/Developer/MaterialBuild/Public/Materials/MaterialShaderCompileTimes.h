// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

class FShaderPipelineType;
class FShaderType;
class FVertexFactoryType;

/** What compiling one shader of a material shader map cost, kept while that shader map's compile is being recorded. */
struct FMaterialShaderCompileTime
{
	const FShaderType* ShaderType = nullptr;
	/** Null for a material shader. */
	const FVertexFactoryType* VertexFactoryType = nullptr;
	/** Null for a shader that is not a pipeline stage. */
	const FShaderPipelineType* PipelineType = nullptr;
	int32 PermutationId = 0;
	/** Time the compile step took, wherever it ran: a shader compile worker, a local thread or a distributed agent. */
	double CompileSeconds = 0.0;
	/** Time preprocessing the shader's source took in this process. */
	double PreprocessSeconds = 0.0;
};

/**
 * Keeps the per-shader compile and preprocess times of chosen material shader map compiles, which the shader compiler
 * otherwise only sums per shader map before it releases the jobs. Game thread only.
 */
namespace UE::MaterialShaderCompileTimes
{
	/**
	 * Starts keeping the times of the shader map compiling with CompilingId (FMaterial::GetGameThreadCompilingShaderMapId).
	 * Each call needs its own StopRecording: requests that share a compiling shader map each record it, and its times are
	 * kept until the last of them stops.
	 */
	UE_API void StartRecording(uint32 CompilingId);

	/** Ends one recording of CompilingId and returns the times kept so far. */
	UE_API TArray<FMaterialShaderCompileTime> StopRecording(uint32 CompilingId);
}

#undef UE_API

#endif // WITH_EDITOR
