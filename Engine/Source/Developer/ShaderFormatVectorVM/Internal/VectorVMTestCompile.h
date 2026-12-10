// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderFormatVectorVM.h"

/** HLSLcc (VVM_1_0) path: preprocess + compile, returns raw compilation output. */
extern SHADERFORMATVECTORVM_API bool TestCompileVectorVMShader(const FShaderCompilerInput& Input, FVectorVMCompilationOutput& VMCompilationOutput, bool bSkipBackendOptimizations);

/** DXC/SPIR-V (VVM_DXC) path: preprocess + compile, returns raw compilation output. */
extern SHADERFORMATVECTORVM_API bool TestCompileVectorVMShaderDXC(const FShaderCompilerInput& Input, FVectorVMCompilationOutput& OutVMOutput);

/**
 * Total size of the cbuffers declared in Input's HLSL, in the packing both VM compilers use. In the VM constant table
 * the cbuffer data occupies [0, OutBytes) and the compiled InternalConstantData follows, so this is where literals
 * start. OutPreprocessedSource, when given, receives the preprocessed HLSL the layout was read from.
 */
extern SHADERFORMATVECTORVM_API bool TestGetVectorVMCbufferByteSize(const FShaderCompilerInput& Input, uint32& OutBytes, FString& OutError,
	FString* OutPreprocessedSource = nullptr);
