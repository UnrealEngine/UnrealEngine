// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

struct FIrModule;
struct FVectorVMCompilationOutput;

/**
 * VM-op level of the VVM_DXC pipeline: builds the optimized program the runtime executes
 * (FVectorVMCompilationOutput::OptimizedProgram) from the IR, so the caller can skip VectorVM::Optimizer.
 *
 * It does what OptimizeVectorVMScript (Runtime/VectorVM/Private/VectorVMOptimizer.cpp) does to compiler bytecode, as
 * passes over an instruction list whose values are the IR's SSA values: input mapping, scheduling of acquireindex,
 * outputs and independent ops, output grouping, op fusion, the remap tables, register allocation, output aliasing and
 * encoding. The optimizer's known quirks are not reproduced, so the result can differ from running the optimizer on
 * ByteCode; VectorVMCompilerTest -dxc compares the two.
 *
 * Runs after VectorVMIRCodegen, whose constant offsets (FIrNode::AllocatedReg of constant nodes) and function table it
 * uses. On success fills OptimizedProgram and OptimizedAssembly and sets bIsOptimized. On failure leaves bIsOptimized
 * false (the caller then runs the legacy optimizer on ByteCode) and describes the problem in OutError.
 */
bool VectorVMIRFinalize(const FIrModule& Module, FVectorVMCompilationOutput& InOutOutput, FString& OutError);
