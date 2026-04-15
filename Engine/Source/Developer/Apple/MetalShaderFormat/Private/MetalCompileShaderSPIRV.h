// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ShaderCompilerCommon.h"
#include "MetalShaderCompiler.h"
#include "HlslccHeaderWriter.h"
#include "SpirvReflectCommon.h"
#include "ShaderConductorContext.h"

struct FMetalSpecConstContext
{
	CrossCompiler::FShaderConductorContext* CompilerContext = nullptr;
	spv_reflect::ShaderModule* Reflection = nullptr;
	const FSpirvReflectBindings* UnspecializedBindings = nullptr;
};

class FMetalCompileShaderSPIRV
{
public:
	static void DoCompileMetalShader(
		const FShaderCompilerInput& Input,
		const FShaderParameterParser& ShaderParameterParser,
		FShaderCompilerOutput& Output,
		const FString& InPreprocessedShader,
		uint32 VersionEnum,
		EMetalGPUSemantics Semantics,
		uint32 MaxUnrollLoops,
		EShaderFrequency Frequency,
		bool bDumpDebugInfo,
		const FString& Standard,
		const FString& MinOSVersion
	);
};
