// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMAssembler.h"

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMTestHarness.h"

namespace VVMTest
{

namespace AssemblerPrivate
{
	struct FOpInfo
	{
		const TCHAR* Name;
		int32 NumInputs;
		int32 NumOutputs;
	};

#define VVM_OP_XM(OpCode, Category, NumInputs, NumOutputs, ...) FOpInfo{ TEXT(#OpCode), NumInputs, NumOutputs },
	static const FOpInfo GOpInfo[] =
	{
		VVM_OP_XM_LIST
	};
#undef VVM_OP_XM

	static_assert(UE_ARRAY_COUNT(GOpInfo) == (int32)EVectorVMOp::NumOpcodes);
}

const TCHAR* GetOpName(EVectorVMOp Op)
{
	const int32 Index = (int32)Op;
	if (Index < 0 || Index >= (int32)EVectorVMOp::NumOpcodes)
	{
		return TEXT("<invalid>");
	}
	return AssemblerPrivate::GOpInfo[Index].Name;
}

int32 GetOpNumInputs(EVectorVMOp Op)
{
	return AssemblerPrivate::GOpInfo[(int32)Op].NumInputs;
}

int32 GetOpNumOutputs(EVectorVMOp Op)
{
	return AssemblerPrivate::GOpInfo[(int32)Op].NumOutputs;
}

void FAssembler::Write8(uint8 Value)
{
	Bytecode.Add(Value);
}

void FAssembler::Write16(uint16 Value)
{
	Bytecode.Add((uint8)(Value & 0xFF));
	Bytecode.Add((uint8)(Value >> 8));
}

void FAssembler::Fail(const TCHAR* What)
{
	AddFailure(FString::Printf(TEXT("assembler: %s; the program is replaced by a bare done"), What));
	bFailed = true;
}

void FAssembler::WriteOperandIndex(const FOperand& Operand)
{
	if (Operand.bConstant)
	{
		if (Operand.Index >= 0x4000)
		{
			Fail(TEXT("constant index out of range"));
			return;
		}
		Write16((uint16)(Operand.Index * sizeof(uint32)));
	}
	else
	{
		Write16(Operand.Index);
	}
}

FAssembler& FAssembler::Op(EVectorVMOp OpCode, TConstArrayView<FOperand> Inputs, uint16 OutReg)
{
	if (Inputs.Num() < 1 || Inputs.Num() > 3 || Inputs.Num() != GetOpNumInputs(OpCode))
	{
		Fail(*FString::Printf(TEXT("%s takes %d inputs, %d given"), GetOpName(OpCode), GetOpNumInputs(OpCode), Inputs.Num()));
		return *this;
	}

	auto Location = [&Inputs](int32 Idx)
	{
		return Inputs.IsValidIndex(Idx) && Inputs[Idx].bConstant ? EVectorVMOperandLocation::Constant : EVectorVMOperandLocation::Register;
	};

	Write8((uint8)OpCode);
	Write8(VectorVM::CreateSrcOperandMask(Location(0), Location(1), Location(2)));
	for (const FOperand& Operand : Inputs)
	{
		WriteOperandIndex(Operand);
	}
	Write16(OutReg);
	return *this;
}

FAssembler& FAssembler::Input(EVectorVMOp OpCode, uint16 DataSet, uint16 InputIdx, uint16 DstReg)
{
	if (OpCode < EVectorVMOp::inputdata_float || OpCode > EVectorVMOp::inputdata_noadvance_half)
	{
		Fail(TEXT("Input needs an inputdata op"));
		return *this;
	}
	Write8((uint8)OpCode);
	Write16(DataSet);
	Write16(InputIdx);
	Write16(DstReg);
	return *this;
}

FAssembler& FAssembler::AcquireIndex(uint16 DataSet, FOperand Keep, uint16 OutReg)
{
	Write8((uint8)EVectorVMOp::acquireindex);
	Write8(Keep.bConstant ? 1 : 0);
	Write16(DataSet);
	WriteOperandIndex(Keep);
	Write16(OutReg);
	return *this;
}

FAssembler& FAssembler::Output(EVectorVMOp OpCode, uint16 DataSet, uint16 IndexReg, FOperand Src, uint16 DstIdx)
{
	if (OpCode != EVectorVMOp::outputdata_float && OpCode != EVectorVMOp::outputdata_int32 && OpCode != EVectorVMOp::outputdata_half)
	{
		Fail(TEXT("Output needs an outputdata op"));
		return *this;
	}
	Write8((uint8)OpCode);
	Write8(Src.bConstant ? 1 : 0);
	Write16(DataSet);
	Write16(IndexReg);
	WriteOperandIndex(Src);
	Write16(DstIdx);
	return *this;
}

FAssembler& FAssembler::UpdateID(uint16 DataSet, uint16 IDIndexReg, uint16 IDTagReg)
{
	Write8((uint8)EVectorVMOp::update_id);
	Write16(DataSet);
	Write16(IDIndexReg);
	Write16(IDTagReg);
	return *this;
}

FAssembler& FAssembler::AcquireID(uint16 DataSet, uint16 OutIDIndexReg, uint16 OutIDTagReg)
{
	Write8((uint8)EVectorVMOp::acquire_id);
	Write16(DataSet);
	Write16(OutIDIndexReg);
	Write16(OutIDTagReg);
	return *this;
}

FAssembler& FAssembler::ExecIndex(uint16 OutReg)
{
	Write8((uint8)EVectorVMOp::exec_index);
	Write16(OutReg);
	return *this;
}

FAssembler& FAssembler::EnterStatScope(uint16 ScopeId)
{
	Write8((uint8)EVectorVMOp::enter_stat_scope);
	Write16(ScopeId);
	return *this;
}

FAssembler& FAssembler::ExitStatScope()
{
	Write8((uint8)EVectorVMOp::exit_stat_scope);
	return *this;
}

FAssembler& FAssembler::ExternalFunctionCall(uint16 FunctionIdx, TConstArrayView<FOperand> Inputs, TConstArrayView<uint16> OutRegs)
{
	Write8((uint8)EVectorVMOp::external_func_call);
	Write16(FunctionIdx);
	for (const FOperand& Operand : Inputs)
	{
		if (Operand.bConstant)
		{
			WriteOperandIndex(Operand);
		}
		else
		{
			if (Operand.Index >= 0x8000)
			{
				Fail(TEXT("external function input register out of range"));
				continue;
			}
			Write16(Operand.Index | 0x8000);
		}
	}
	for (uint16 OutReg : OutRegs)
	{
		Write16(OutReg);
	}
	return *this;
}

FAssembler& FAssembler::Done()
{
	if (bFailed)
	{
		Bytecode.Reset();
	}
	Write8((uint8)EVectorVMOp::done);
	return *this;
}

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
