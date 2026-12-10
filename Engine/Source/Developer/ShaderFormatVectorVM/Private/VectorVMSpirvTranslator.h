// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Tuple.h"

struct FShaderCompilerInput;
struct FVectorVMCompilationOutput;

/**
 * Translates a SPIR-V module produced by ShaderConductor/DXC from HLSL into VectorVM bytecode.
 *
 * Pipeline: SPIR-V -> scalar IR graph (VectorVMSpirvToIR.cpp) -> optimization passes (VectorVMIRPasses.cpp) -> register
 * allocation and bytecode emission (VectorVMIRCodegen.cpp) -> assembly text (VectorVMIRAssembly.cpp).
 *
 * The SPIR-V is expected to have been compiled with -Gfa and run through OptimizeSpirvForVectorVM, so it is fully
 * inlined, loop-unrolled and branch-free. The output uses the same FVectorVMCompilationOutput layout as the HLSLcc
 * (VVM_1_0) path, so the VectorVM optimizer and runtime consume it unchanged.
 *
 * @param Spirv                         Raw 32-bit SPIR-V words.
 * @param Input                         Original shader compiler input (debug paths, entry point, flags).
 * @param OutOutput                     Receives bytecode, register count, constant and external function tables.
 * @param DeclaredCbufferLayout         Optional (cbuffer name, declared size in bytes) list in HLSL declaration
 *                                      order. Cbuffers DXC pruned entirely still contribute to the flat layout, so
 *                                      constant offsets match the HLSLcc layout.
 * @param DeclaredMemberCStructOffsets  Optional C-struct (not D3D-packed) member offsets parsed from the HLSL.
 * @return true on success; on failure OutOutput.Errors describes the problem.
 */
bool TranslateSpirvToVectorVM(
	TArrayView<const uint32> Spirv,
	const FShaderCompilerInput& Input,
	FVectorVMCompilationOutput& OutOutput,
	const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout,
	const TMap<FString, uint32>* DeclaredMemberCStructOffsets);
