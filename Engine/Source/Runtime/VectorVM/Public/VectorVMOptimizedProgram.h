// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Serialization/Archive.h"

/**
 * A VectorVM program in its optimized form: the final bytecode plus the tables and counts the runtime needs, before
 * it is frozen into context data.
 *
 * VectorVM::Optimizer produces this form from compiler bytecode at load or cook time. A shader format that optimizes
 * on its own (VVM_DXC) returns it directly, and the caller freezes it with VectorVM::Bridge::FreezeOptimizedProgram
 * instead of running the optimizer. The bytecode uses the optimized encoding: operands index one register table laid
 * out as [temps][constants][inputs x2][outputs], there is no constant mask byte, and the program ends with eight
 * done ops and a trailing zero byte.
 *
 * The external function table and the hash id are not part of the program. The caller supplies both when freezing,
 * as it does for optimizer output.
 */
struct FVectorVMOptimizedProgram
{
	TArray<uint8> Bytecode;

	/** Remapped constant index -> 32-bit index into the concatenated constant tables (the optimizer's ConstRemap[1]). */
	TArray<uint16> ConstRemap;

	/** Remapped input index -> register index within the input data set and type. */
	TArray<uint16> InputRemapTable;

	/** 8 entries per input data set: offsets into InputRemapTable per input type, see VectorVMOptimizer.cpp step 15. */
	TArray<uint16> InputDataSetOffsets;

	/** Indexed by output serial index. */
	TArray<uint8> OutputRemapDataSetIdx;
	TArray<uint16> OutputRemapDataType;
	TArray<uint16> OutputRemapDst;

	/** Inputs and outputs per external function the program was built for; freezing rejects a caller table that differs. */
	TArray<int32> ExtFnNumInputs;
	TArray<int32> ExtFnNumOutputs;

	uint32 MaxOutputDataSet = 0;
	uint16 NumConstsAlloced = 0;
	uint32 NumTempRegisters = 0;
	uint16 NumNoAdvanceInputs = 0;
	uint16 NumOutputInstructions = 0;
	uint32 MaxExtFnRegisters = 0;
	uint32 NumDummyRegsReq = 0;
	int32 MaxExtFnUsed = -1;
	uint32 Flags = 0;

	bool IsEmpty() const
	{
		return Bytecode.IsEmpty();
	}

	friend FArchive& operator<<(FArchive& Ar, FVectorVMOptimizedProgram& Program)
	{
		Ar << Program.Bytecode;
		Ar << Program.ConstRemap;
		Ar << Program.InputRemapTable;
		Ar << Program.InputDataSetOffsets;
		Ar << Program.OutputRemapDataSetIdx;
		Ar << Program.OutputRemapDataType;
		Ar << Program.OutputRemapDst;
		Ar << Program.ExtFnNumInputs;
		Ar << Program.ExtFnNumOutputs;
		Ar << Program.MaxOutputDataSet;
		Ar << Program.NumConstsAlloced;
		Ar << Program.NumTempRegisters;
		Ar << Program.NumNoAdvanceInputs;
		Ar << Program.NumOutputInstructions;
		Ar << Program.MaxExtFnRegisters;
		Ar << Program.NumDummyRegsReq;
		Ar << Program.MaxExtFnUsed;
		Ar << Program.Flags;
		return Ar;
	}
};
