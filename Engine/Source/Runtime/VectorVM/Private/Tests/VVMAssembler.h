// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "CoreMinimal.h"
#include "VectorVM.h"

namespace VVMTest
{

/** An instruction operand: a temp register, or a 32-bit slot in the constant table. */
struct FOperand
{
	bool bConstant = false;
	uint16 Index = 0;
};

inline FOperand Reg(uint16 Index)
{
	return FOperand{ false, Index };
}

inline FOperand Const(uint16 Index)
{
	return FOperand{ true, Index };
}

/** Name of an opcode, independent of WITH_EDITOR. */
const TCHAR* GetOpName(EVectorVMOp Op);
int32 GetOpNumInputs(EVectorVMOp Op);
int32 GetOpNumOutputs(EVectorVMOp Op);

/**
 * Writes compiler-format ("original") bytecode, the input format of OptimizeVectorVMScript.
 * Constant operands are given as 32-bit table indices and written as the byte offsets the compiler emits.
 */
class FAssembler
{
public:
	/** ALU op: op, srcConstMask, inputs..., output. */
	FAssembler& Op(EVectorVMOp OpCode, TConstArrayView<FOperand> Inputs, uint16 OutReg);

	/** inputdata_*: op, dataSet, inputIdx, dstReg. InputIdx is relative to the type's InputRegisterTypeOffsets. */
	FAssembler& Input(EVectorVMOp OpCode, uint16 DataSet, uint16 InputIdx, uint16 DstReg);

	/** acquireindex: op, constFlag, dataSet, keep, outIndexReg. A lane is kept when bit 31 of Keep is set. */
	FAssembler& AcquireIndex(uint16 DataSet, FOperand Keep, uint16 OutReg);

	/** outputdata_*: op, constFlag, dataSet, indexReg, src, dstIdx. DstIdx is relative to the type's OutputRegisterTypeOffsets. */
	FAssembler& Output(EVectorVMOp OpCode, uint16 DataSet, uint16 IndexReg, FOperand Src, uint16 DstIdx);

	/** update_id: op, dataSet, idIndexReg, idTagReg. Must follow the acquireindex for DataSet. */
	FAssembler& UpdateID(uint16 DataSet, uint16 IDIndexReg, uint16 IDTagReg);

	/** acquire_id: op, dataSet, outIdIndexReg, outIdTagReg. */
	FAssembler& AcquireID(uint16 DataSet, uint16 OutIDIndexReg, uint16 OutIDTagReg);

	FAssembler& ExecIndex(uint16 OutReg);
	FAssembler& EnterStatScope(uint16 ScopeId);
	FAssembler& ExitStatScope();

	/** external_func_call: op, fnIdx, (input | output)*. Register inputs carry bit 15; 0xFFFF marks an unused output. */
	FAssembler& ExternalFunctionCall(uint16 FunctionIdx, TConstArrayView<FOperand> Inputs, TConstArrayView<uint16> OutRegs);

	/** Ends the program. After a reported assembler error the whole program becomes a bare done. */
	FAssembler& Done();

	const TArray<uint8>& GetBytecode() const
	{
		return Bytecode;
	}

private:
	void Fail(const TCHAR* What);
	void Write8(uint8 Value);
	void Write16(uint16 Value);
	void WriteOperandIndex(const FOperand& Operand);

	TArray<uint8> Bytecode;
	bool bFailed = false;
};

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
