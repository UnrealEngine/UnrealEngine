// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

struct FVectorVMCompilationOutput;

/**
 * Declared types of the data a script reads, so generated values stay in the domain the script expects: Niagara bools are
 * 0 / -1 and the VM's select and logic ops are bitwise, so feeding 1 or a float bit pattern to a bool makes the two
 * compilers legitimately disagree.
 */
struct FVMExecDataTypes
{
	enum class EKind : uint8
	{
		Float,
		Int,
		Bool,
	};

	/** One entry per cbuffer dword, in constant-table order. Empty when the cbuffers could not be typed. */
	TArray<EKind> ParameterKinds;
	/** Member name per cbuffer dword ("Name", or "Name.<n>" for multi-dword members), parallel to ParameterKinds. */
	TArray<FString> ParameterNames;
	/** (DataSet << 16) | Register for every register read with InputDataBool or InputDataNoadvanceBool. */
	TSet<uint32> BoolInputRegisters;
	/** Per external function name: the kind of each output component, from its out parameters in declaration order. */
	TMap<FString, TArray<EKind>> ExternalFunctionOutputKinds;
	/** Why ParameterKinds is empty, when it is. */
	FString Note;
};

/** Reads cbuffer member types and bool input registers from preprocessed HLSL; CbufferBytes cross-checks the layout. */
FVMExecDataTypes ParseVMExecDataTypes(const FString& PreprocessedSource, uint32 CbufferBytes);

/**
 * Runs compiled VectorVM bytecode on the real VM runtime (optimizer + ExecVectorVMState) with generated input data, so
 * two compilations of the same HLSL can be compared on the values they compute rather than on their op streams.
 */
struct FVMExecOptions
{
	/** Largest instance count executed; smaller counts (1 and 5) also run to cover the partial-vector tail. */
	int32 NumInstances = 256;
	uint32 Seed = 1;
	/** Also feed +-INF, NaN, denormals and values at the runtime's 1e-8 guards, which the two compilers may legitimately treat differently. */
	bool bNonFiniteInputs = false;
	float RelTolerance = 1e-4f;
	float AbsTolerance = 1e-6f;
	/** Mismatching channels listed in the report; the counts always cover all of them. */
	int32 MaxReportedChannels = 12;
	/** Instances printed per channel by ExecPrintVectorVM. */
	int32 NumPrintedInstances = 8;
	/** Also log each script as the VectorVM optimizer rewrote it, which is the code that actually runs. */
	bool bDumpOptimizedScript = false;
	/** Cbuffer member values that replace the generated ones: member name -> value, ';' between vector components. */
	TMap<FString, FString> ParameterOverrides;
};

struct FVMExecResult
{
	/** False when the scripts could not be executed at all; Error says why. */
	bool bExecuted = false;
	FString Error;

	int32 NumExternalFunctions = 0;
	int32 NumChannels = 0;
	int32 NumIdentical = 0;
	int32 NumWithinTolerance = 0;
	int32 NumMismatched = 0;
	/** Channels whose value differs between two runs of the same bytecode (rand), excluded from the comparison. */
	int32 NumNondeterministic = 0;
	double MaxRelErrorWithinTolerance = 0.0;

	FString Report;

	bool Passed() const
	{
		return bExecuted && NumMismatched == 0;
	}
};

/**
 * Executes both compilations on identical inputs, parameters and data-interface stubs and compares every output register
 * either of them writes. CbufferBytes is the size of the declared cbuffers (see TestGetVectorVMCbufferByteSize).
 */
FVMExecResult ExecCompareVectorVM(const FVectorVMCompilationOutput& Reference, const TCHAR* ReferenceName, const FVectorVMCompilationOutput& Candidate,
	const TCHAR* CandidateName, uint32 CbufferBytes, const FVMExecDataTypes& Types, const FVMExecOptions& Options);

/** Returns an error naming any ParameterOverrides key that is not a cbuffer member, or an empty string. */
FString ValidateVMExecParameterOverrides(const FVMExecDataTypes& Types, const FVMExecOptions& Options);

/** Executes one compilation and returns a table of the first instances' inputs and outputs, for checking a snippet by eye. */
FVMExecResult ExecPrintVectorVM(const FVectorVMCompilationOutput& Output, const TCHAR* Name, uint32 CbufferBytes, const FVMExecDataTypes& Types,
	const FVMExecOptions& Options);
