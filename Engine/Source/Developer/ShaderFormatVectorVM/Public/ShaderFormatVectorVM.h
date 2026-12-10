// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Serialization/Archive.h"
#include "VectorVM.h"
#include "VectorVMOptimizedProgram.h"

struct FShaderCompilerInput;
struct FShaderCompilerOutput;

/** Ordered table of functions actually called by the VM script. */
struct FCalledVMFunction
{
	FString Name;
	TArray<bool> InputParamLocations;
	int32 NumOutputs;
	FCalledVMFunction() :NumOutputs(0) {}
};

/** A float literal that constant folding turned into NaN or Inf, with the context needed to attribute it back to a module. */
struct FVectorVMNonFiniteConstant
{
	/** Offsets and op indices match the C[N] operands and op numbering printed in the assembly dump. */
	int32 ConstantTableOffset = INDEX_NONE;
	int32 FirstReadOpIndex = INDEX_NONE;

	/** Stat scope enclosing the first read, indexing the script's StatScopes. INDEX_NONE outside any scope. */
	int32 StatScopeIndex = INDEX_NONE;

	float Value = 0.0f;

	/** Raw EVectorVMOp rather than a name because VectorVM::GetOpName is editor only and this is generated in ShaderCompileWorker. */
	uint8 FirstReadOpCode = 0;
};

/** Data which is generated from the hlsl by the VectorVMBackend and fed back into the */
/**
 * One instruction of an optimized program, for tools that compare code (a joined output run is one op but several of
 * these). Not serialized: only an in-process compile fills it.
 */
struct FVectorVMOptimizedInstrInfo
{
	enum class EOperand : uint32
	{
		None      = 0,
		Value     = 1,  // an SSA value the instruction reads
		Const     = 2,  // a 32-bit constant table index (cbuffer first, then literals)
		Input     = 3,  // an input table entry
		Result    = 4,  // an SSA value the instruction writes
		OutputReg = 5,  // an output's destination register in its data set
		ExtFn     = 6,  // an external function table index
	};
	static constexpr uint32 KindShift = 28;
	static constexpr uint32 IdMask = (1u << KindShift) - 1;

	int32 StatScopeIdx = INDEX_NONE;
	uint8 Op = 0;
	uint16 DataSetIdx = 0;
	/** (EOperand << KindShift) | id, in instruction order. */
	TArray<uint32> Operands;
};

struct FVectorVMCompilationOutput
{
	FVectorVMCompilationOutput(): MaxTempRegistersUsed(0), NumOps(0) {}

	TArray<uint8> ByteCode;

	int32 MaxTempRegistersUsed;

	TArray<int32> InternalConstantOffsets;
	TArray<uint8> InternalConstantData;
	TArray<EVectorVMBaseTypes> InternalConstantTypes;

	TArray<FCalledVMFunction> CalledVMFunctionTable;

	TArray<FVectorVMNonFiniteConstant> NonFiniteConstants;

	FString AssemblyAsString;
	uint32 NumOps;

	FString Errors;

	/**
	 * True when OptimizedProgram holds this script's final program. The caller then freezes it with
	 * VectorVM::Bridge::FreezeOptimizedProgram instead of running VectorVM::Optimizer on ByteCode; ByteCode stays filled for
	 * debugging and as the fallback if freezing fails. Only the VVM_DXC path sets it.
	 */
	bool bIsOptimized = false;
	FVectorVMOptimizedProgram OptimizedProgram;

	/** Listing of OptimizedProgram, in the format of VectorVM::Optimizer::GenerateHumanReadableScript. */
	FString OptimizedAssembly;

	/**
	 * Niagara stat scope (index into the script's StatScopes, INDEX_NONE for none) of each op of OptimizedProgram, for
	 * per-module measurements in tools. Not serialized: only an in-process compile fills it.
	 */
	TArray<int32> OptimizedOpStatScopes;

	/** 32-bit constant table index where the literals (InternalConstantData) start; lower indices are the cbuffer. Not serialized. */
	int32 LiteralConstantTableStart = 0;

	/** The instructions of OptimizedProgram, in program order (labels left out). Not serialized. */
	TArray<FVectorVMOptimizedInstrInfo> OptimizedInstrs;

	/** Why the VVM_DXC path left bIsOptimized false, for tools; empty if it was not tried. Not serialized. */
	FString FinalizeError;
};

inline FArchive& operator<<(FArchive& Ar, FCalledVMFunction& Function)
{
	Ar << Function.Name;
	Ar << Function.InputParamLocations;
	Ar << Function.NumOutputs;
	return Ar;
}

inline FArchive& operator<<(FArchive& Ar, FVectorVMNonFiniteConstant& Constant)
{
	Ar << Constant.ConstantTableOffset;
	Ar << Constant.FirstReadOpIndex;
	Ar << Constant.StatScopeIndex;
	Ar << Constant.Value;
	Ar << Constant.FirstReadOpCode;
	return Ar;
}

inline FArchive& operator<<(FArchive& Ar, FVectorVMCompilationOutput& Output)
{
	Ar << Output.ByteCode;
	Ar << Output.MaxTempRegistersUsed;
	Ar << Output.InternalConstantOffsets;
	Ar << Output.InternalConstantData;
	Ar << Output.InternalConstantTypes;
	Ar << Output.CalledVMFunctionTable;
	Ar << Output.NonFiniteConstants;
	Ar << Output.AssemblyAsString;
	Ar << Output.NumOps;
	Ar << Output.Errors;
	Ar << Output.bIsOptimized;
	Ar << Output.OptimizedProgram;
	Ar << Output.OptimizedAssembly;
	return Ar;
}
