// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Serialization/Archive.h"
#include "VectorVM.h"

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
	return Ar;
}
