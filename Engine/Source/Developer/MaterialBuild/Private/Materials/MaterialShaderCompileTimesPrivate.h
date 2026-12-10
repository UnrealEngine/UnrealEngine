// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
