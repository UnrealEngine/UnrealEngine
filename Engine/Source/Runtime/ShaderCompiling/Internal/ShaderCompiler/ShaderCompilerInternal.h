// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderCompilerInternal.h: Shader compiler utilities for internal use by plugins.
=============================================================================*/

#pragma once

#include "ShaderCompilerCore.h"
#include "ShaderCompilerJobTypes.h"

class ITargetPlatform;

LLM_DECLARE_TAG_API(ShaderCompiler, SHADERCOMPILING_API);

namespace ShaderCompiler
{
	SHADERCOMPILING_API FString GetTargetPlatformName(const ITargetPlatform* TargetPlatform);
	SHADERCOMPILING_API bool IsPreprocessOnlyEnabled();
}

/** Wrapper for internal shader compiler utilities that can be accessed by plugins for internal use. */
class FShaderCompileInternalUtilities
{
public:
	/** Execute the specified (single or pipeline) shader compile job. */
	static SHADERCOMPILING_API void ExecuteShaderCompileJob(FShaderCommonCompileJob& Job);

	/** Ensures DumpDebugInfoPath is assigned and tracked by the shader compiling manager. */
	static SHADERCOMPILING_API void EnableDumpDebugInfoForRetry(FShaderCommonCompileJob& Job);

	/** Explicitly dumps debug information for this shader compile job. Call this if debug info must be dumped earlier than the regular compile job completion, e.g. right before a Fatal error. */
	static SHADERCOMPILING_API void DumpDebugInfo(FShaderCommonCompileJob& Job);
};

