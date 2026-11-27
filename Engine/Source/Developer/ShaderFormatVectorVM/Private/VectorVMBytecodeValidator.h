// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ShaderCompilerCore.h"
#include "ShaderPreprocessTypes.h"

/**
 * Runs the HLSLcc (VVM_1_0) compilation path alongside the DXC (VVM_DXC) path and compares FVectorVMCompilationOutput
 * from both, logging a detailed diff report on any mismatch.
 *
 * Called from CompileVectorVMShaderDXC() when r.VectorVM.Compiler.ValidateDXC=1.
 */
void ValidateVectorVMBytecode(
    const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, const struct FVectorVMCompilationOutput& DXCOutput
);
