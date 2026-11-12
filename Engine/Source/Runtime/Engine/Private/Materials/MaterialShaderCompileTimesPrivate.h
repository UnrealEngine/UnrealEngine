// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

class FShaderCompileJob;
class FShaderPipelineType;

namespace UE::MaterialShaderCompileTimes
{
	/** Called by FMaterialShaderMap for each finished job of its compile; PipelineType is the pipeline the job's shader is a stage of, or null. */
	void RecordJob(uint32 CompilingId, const FShaderCompileJob& Job, const FShaderPipelineType* PipelineType);
}

#endif // WITH_EDITOR
