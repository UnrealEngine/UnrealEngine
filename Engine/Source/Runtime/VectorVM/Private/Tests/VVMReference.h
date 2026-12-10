// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "CoreMinimal.h"
#include "VectorVM.h"

#include <atomic>

namespace VVMTest
{

/** Scalar form of an external function, used by both the reference and (through an adapter) the VM. */
struct FTestExternalFunction
{
	int32 NumInputs = 0;
	int32 NumOutputs = 0;
	TFunction<void(TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)> Function;
	/**
	 * When the VM runs the function, write a marker value to each of an instance's outputs before reading that instance's
	 * inputs, as some Niagara data interfaces do. A program whose inputs share registers with the outputs then reads the
	 * marker instead of its input.
	 */
	bool bWritesOutputsBeforeReadingInputs = false;
	/** When set, the VM adds the number of instances it runs the function for. The reference does not count. */
	std::atomic<int32>* VMInstanceCount = nullptr;
};

/** A program in compiler format plus the constant table and external functions it was assembled against. */
struct FTestProgram
{
	FString Name;
	TArray<uint8> Bytecode;
	TArray<uint32> Constants;
	TArray<FTestExternalFunction> ExternalFunctions;
};

/**
 * Columns of one data set, grouped by type in the order the VM expects (float, int32, half).
 * The register index of column K of type T is InputRegisterTypeOffsets[T] + K.
 */
struct FDataSetBuffers
{
	TArray<TArray<uint32>> Floats;
	TArray<TArray<uint32>> Ints;
	TArray<TArray<uint16>> Halfs;
};

struct FOutputLayout
{
	int32 NumFloats = 0;
	int32 NumInts = 0;
	int32 NumHalfs = 0;
};

/**
 * Persistent-ID state of one data set (FDataSetMeta::IDTable, FreeIDTable, NumFreeIDs, NumSpawnedIDs, MaxUsedID).
 * FreeIDTable.Num() is the table capacity: acquire_id records spawned IDs downwards from the end of the allocation.
 */
struct FIDTables
{
	bool bEnabled = false;
	TArray<int32> IDTable;
	TArray<int32> FreeIDTable;
	TArray<int32> SpawnedIDsTable;
	int32 NumFreeIDs = 0;
	int32 NumSpawnedIDs = 0;
	int32 MaxUsedID = INDEX_NONE;
	int32 IDAcquireTag = 0;
};

struct FTestOutput
{
	/** Only the first NumOutputInstances[DataSet] entries of each column are meaningful. */
	TArray<FDataSetBuffers> DataSets;
	TArray<int32> NumOutputInstances;
	int32 NumInstances = 0;
	/** Final ID state per data set; only entries with bEnabled are meaningful. */
	TArray<FIDTables> IDs;
};

/** Everything needed to execute a program, shared by the reference and the VM harness. */
struct FTestCase
{
	FTestProgram Program;
	TArray<FDataSetBuffers> Inputs;
	TArray<FOutputLayout> Outputs;
	/** Initial ID state per data set, for programs that use update_id / acquire_id. */
	TArray<FIDTables> IDs;
};

inline uint32 AsBits(float Value)
{
	return FMath::AsUInt(Value);
}

inline float AsFloat(uint32 Bits)
{
	return FMath::AsFloat(Bits);
}

/**
 * Deliberately naive per-instance scalar interpreter for compiler-format bytecode.
 * It is written from the op semantics, not from the SIMD runtime: every instance runs the whole program
 * on its own zeroed register file, and acquireindex/output compaction is a running counter per data set.
 * update_id maps each kept instance's ID to its output index and pushes the IDs of killed instances onto the
 * free list in instance order. acquire_id pops free IDs and records them in the spawned region at the end of the
 * free table as a single chunk would (multi-chunk runs order that region per chunk, so it is compared as a set).
 */
class FReferenceInterpreter
{
public:
	/** Returns false and fills OutError if the bytecode cannot be decoded. */
	static bool Run(const FTestCase& TestCase, int32 NumInstances, FTestOutput& OutResult, FString& OutError);

	/** Scalar semantics of one ALU op. Returns false for an op the reference does not implement. */
	static bool EvalOp(EVectorVMOp Op, const uint32* Inputs, uint32& OutValue);
};

/** Float to half with round-to-nearest-even, independent of the VM's SIMD conversion. */
uint16 FloatToHalfRTNE(float Value);
float HalfToFloat(uint16 Value);

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
