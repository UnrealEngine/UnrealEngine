// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ShaderCompilerCore.h"
#include "ShaderPreprocessTypes.h"

/**
 * DXC/SPIR-V based compilation path for VectorVM (VVM_DXC).
 *
 * Compiles preprocessed HLSL to VectorVM bytecode using ShaderConductor (DXC backend) to produce SPIR-V, then
 * translates the SPIR-V to VectorVM bytecode via TranslateSpirvToVectorVM.
 *
 * Console variables:
 *   r.VectorVM.Compiler.ValidateDXC  - also run HLSLcc path and compare output
 *   r.VectorVM.Compiler.DXCOptLevel  - SPIR-V optimization level (0=none, 1=basic)
 */
bool CompileVectorVMShaderDXC(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output);
