// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMReference.h"

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMAssembler.h"

namespace VVMTest
{

namespace ReferencePrivate
{
	constexpr uint32 TrueMask = 0xFFFFFFFFu;
	constexpr float DivEpsilon = 1.e-8f;

	struct FRefOperand
	{
		bool bConstant = false;
		bool bValid = true;
		uint16 Index = 0;
	};

	struct FRefInstruction
	{
		EVectorVMOp Op = EVectorVMOp::done;
		uint16 DataSet = 0;
		uint16 Aux = 0;
		TArray<FRefOperand, TInlineAllocator<4>> Inputs;
		TArray<uint16, TInlineAllocator<4>> Outputs;
	};

	static bool IsPlainAluOp(EVectorVMOp Op)
	{
		return (Op >= EVectorVMOp::add && Op <= EVectorVMOp::b2i)
			|| Op == EVectorVMOp::noise2D
			|| Op == EVectorVMOp::noise3D
			|| Op == EVectorVMOp::fasi
			|| Op == EVectorVMOp::iasf;
	}

	class FReader
	{
	public:
		explicit FReader(TConstArrayView<uint8> InBytes)
			: Bytes(InBytes)
		{
		}

		bool Read8(uint8& Out)
		{
			if (Offset + 1 > Bytes.Num())
			{
				return false;
			}
			Out = Bytes[Offset++];
			return true;
		}

		bool Read16(uint16& Out)
		{
			if (Offset + 2 > Bytes.Num())
			{
				return false;
			}
			Out = (uint16)(Bytes[Offset] | (Bytes[Offset + 1] << 8));
			Offset += 2;
			return true;
		}

		int32 GetOffset() const
		{
			return Offset;
		}

		bool AtEnd() const
		{
			return Offset >= Bytes.Num();
		}

	private:
		TConstArrayView<uint8> Bytes;
		int32 Offset = 0;
	};

	static bool MakeConstOperand(uint16 ByteOffset, FRefOperand& Out, FString& OutError)
	{
		if ((ByteOffset & 3) != 0)
		{
			OutError = FString::Printf(TEXT("constant offset %u is not 4-byte aligned"), ByteOffset);
			return false;
		}
		Out.bConstant = true;
		Out.Index = ByteOffset >> 2;
		return true;
	}

	static bool Decode(const FTestProgram& Program, TArray<FRefInstruction>& OutInstructions, FString& OutError)
	{
		FReader Reader(Program.Bytecode);
		bool bSawDone = false;
		while (!Reader.AtEnd() && !bSawDone)
		{
			const int32 InsOffset = Reader.GetOffset();
			uint8 OpByte = 0;
			Reader.Read8(OpByte);
			if (OpByte >= (uint8)EVectorVMOp::NumOpcodes)
			{
				OutError = FString::Printf(TEXT("bad opcode %u at %d"), OpByte, InsOffset);
				return false;
			}

			FRefInstruction& Ins = OutInstructions.AddDefaulted_GetRef();
			Ins.Op = (EVectorVMOp)OpByte;
			bool bOk = true;
			uint16 Value = 0;

			if (IsPlainAluOp(Ins.Op))
			{
				uint8 Mask = 0;
				bOk &= Reader.Read8(Mask);
				const int32 NumInputs = GetOpNumInputs(Ins.Op);
				for (int32 InputIdx = 0; InputIdx < NumInputs && bOk; ++InputIdx)
				{
					bOk &= Reader.Read16(Value);
					FRefOperand& Operand = Ins.Inputs.AddDefaulted_GetRef();
					if (Mask & (1 << InputIdx))
					{
						bOk &= MakeConstOperand(Value, Operand, OutError);
					}
					else
					{
						Operand.Index = Value;
					}
				}
				bOk &= Reader.Read16(Value);
				Ins.Outputs.Add(Value);
			}
			else
			{
				switch (Ins.Op)
				{
					case EVectorVMOp::done:
					{
						bSawDone = true;
					} break;

					case EVectorVMOp::inputdata_float:
					case EVectorVMOp::inputdata_int32:
					case EVectorVMOp::inputdata_half:
					case EVectorVMOp::inputdata_noadvance_float:
					case EVectorVMOp::inputdata_noadvance_int32:
					case EVectorVMOp::inputdata_noadvance_half:
					{
						bOk &= Reader.Read16(Ins.DataSet);
						bOk &= Reader.Read16(Ins.Aux);
						bOk &= Reader.Read16(Value);
						Ins.Outputs.Add(Value);
					} break;

					case EVectorVMOp::outputdata_float:
					case EVectorVMOp::outputdata_int32:
					case EVectorVMOp::outputdata_half:
					{
						uint8 ConstFlag = 0;
						bOk &= Reader.Read8(ConstFlag);
						bOk &= Reader.Read16(Ins.DataSet);
						bOk &= Reader.Read16(Value);
						Ins.Inputs.Add(FRefOperand{ false, true, Value });
						bOk &= Reader.Read16(Value);
						FRefOperand& Src = Ins.Inputs.AddDefaulted_GetRef();
						if (ConstFlag & 1)
						{
							bOk &= MakeConstOperand(Value, Src, OutError);
						}
						else
						{
							Src.Index = Value;
						}
						bOk &= Reader.Read16(Ins.Aux);
					} break;

					case EVectorVMOp::acquireindex:
					{
						uint8 ConstFlag = 0;
						bOk &= Reader.Read8(ConstFlag);
						bOk &= Reader.Read16(Ins.DataSet);
						bOk &= Reader.Read16(Value);
						FRefOperand& Keep = Ins.Inputs.AddDefaulted_GetRef();
						if (ConstFlag & 1)
						{
							bOk &= MakeConstOperand(Value, Keep, OutError);
						}
						else
						{
							Keep.Index = Value;
						}
						bOk &= Reader.Read16(Value);
						Ins.Outputs.Add(Value);
					} break;

					case EVectorVMOp::exec_index:
					{
						bOk &= Reader.Read16(Value);
						Ins.Outputs.Add(Value);
					} break;

					case EVectorVMOp::update_id:
					case EVectorVMOp::acquire_id:
					{
						bOk &= Reader.Read16(Ins.DataSet);
						uint16 IndexReg = 0;
						uint16 TagReg = 0;
						bOk &= Reader.Read16(IndexReg);
						bOk &= Reader.Read16(TagReg);
						if (Ins.Op == EVectorVMOp::update_id)
						{
							Ins.Inputs.Add(FRefOperand{ false, true, IndexReg });
							Ins.Inputs.Add(FRefOperand{ false, true, TagReg });
						}
						else
						{
							Ins.Outputs.Add(IndexReg);
							Ins.Outputs.Add(TagReg);
						}
					} break;

					case EVectorVMOp::enter_stat_scope:
					{
						bOk &= Reader.Read16(Ins.Aux);
					} break;

					case EVectorVMOp::exit_stat_scope:
					{
					} break;

					case EVectorVMOp::external_func_call:
					{
						bOk &= Reader.Read16(Ins.Aux);
						if (!Program.ExternalFunctions.IsValidIndex(Ins.Aux))
						{
							OutError = FString::Printf(TEXT("external function %u is not bound"), Ins.Aux);
							return false;
						}
						const FTestExternalFunction& Function = Program.ExternalFunctions[Ins.Aux];
						for (int32 InputIdx = 0; InputIdx < Function.NumInputs && bOk; ++InputIdx)
						{
							bOk &= Reader.Read16(Value);
							FRefOperand& Operand = Ins.Inputs.AddDefaulted_GetRef();
							if (Value == 0xFFFF)
							{
								Operand.bValid = false;
							}
							else if (Value & 0x8000)
							{
								Operand.Index = Value & 0x7FFF;
							}
							else
							{
								bOk &= MakeConstOperand(Value, Operand, OutError);
							}
						}
						for (int32 OutputIdx = 0; OutputIdx < Function.NumOutputs && bOk; ++OutputIdx)
						{
							bOk &= Reader.Read16(Value);
							Ins.Outputs.Add(Value);
						}
					} break;

					default:
					{
						OutError = FString::Printf(TEXT("op %s at %d is not supported by the reference"), GetOpName(Ins.Op), InsOffset);
						return false;
					}
				}
			}

			if (!bOk)
			{
				if (OutError.IsEmpty())
				{
					OutError = FString::Printf(TEXT("truncated instruction %s at %d"), GetOpName(Ins.Op), InsOffset);
				}
				return false;
			}
		}

		if (!bSawDone)
		{
			OutError = TEXT("program does not end in done");
			return false;
		}
		return true;
	}

	static uint32 FloatToIntTruncate(float Value)
	{
		if (!(Value > -2147483648.0f && Value < 2147483648.0f))
		{
			return 0x80000000u;
		}
		return (uint32)(int32)Value;
	}

	static uint32 SelectBits(uint32 Mask, uint32 A, uint32 B)
	{
		return (Mask & A) | (~Mask & B);
	}

	static uint32 Bool(bool bValue)
	{
		return bValue ? TrueMask : 0u;
	}

	static int32 SafeIntDivide(int32 Numerator, int32 Denominator)
	{
		if (Denominator == 0)
		{
			return 0;
		}
		if (Denominator == -1 && Numerator == MIN_int32)
		{
			return MAX_int32;
		}
		return Numerator / Denominator;
	}

	static float Acos(float A)
	{
		const float S = (1.0f - A) * (1.0f + A);
		const float SqrtS = S > DivEpsilon ? FMath::Sqrt(S) : 0.0f;
		return FMath::Atan2(SqrtS, A);
	}

	static uint32 EvalOpBits(EVectorVMOp Op, const uint32* In, bool& bOutSupported);
}

bool FReferenceInterpreter::EvalOp(EVectorVMOp Op, const uint32* Inputs, uint32& OutValue)
{
	bool bSupported = true;
	OutValue = ReferencePrivate::EvalOpBits(Op, Inputs, bSupported);
	return bSupported;
}

uint32 ReferencePrivate::EvalOpBits(EVectorVMOp Op, const uint32* In, bool& bOutSupported)
{
	using namespace ReferencePrivate;

	const float A = AsFloat(In[0]);
	const float B = AsFloat(In[1]);
	const float C = AsFloat(In[2]);
	const int32 IA = (int32)In[0];
	const int32 IB = (int32)In[1];
	const int32 IC = (int32)In[2];

	switch (Op)
	{
		case EVectorVMOp::add:         return AsBits(A + B);
		case EVectorVMOp::sub:         return AsBits(A - B);
		case EVectorVMOp::mul:         return AsBits(A * B);
		case EVectorVMOp::div:         return AsBits(FMath::Abs(B) > DivEpsilon ? A / B : 0.0f);
		case EVectorVMOp::mad:         return AsBits(A * B + C);
		case EVectorVMOp::lerp:        return AsBits(A + C * (B - A));
		case EVectorVMOp::rcp:         return AsBits(FMath::Abs(A) > DivEpsilon ? 1.0f / A : 0.0f);
		case EVectorVMOp::rsq:         return AsBits(A > DivEpsilon ? 1.0f / FMath::Sqrt(A) : 0.0f);
		case EVectorVMOp::sqrt:        return AsBits(A > DivEpsilon ? FMath::Sqrt(A) : 0.0f);
		// VectorNegate is 0 - x, so neg(+0) is +0 rather than -0.
		case EVectorVMOp::neg:         return AsBits(0.0f - A);
		case EVectorVMOp::abs:         return In[0] & 0x7FFFFFFFu;
		case EVectorVMOp::exp:         return AsBits(FMath::Exp(A));
		case EVectorVMOp::exp2:        return AsBits(FMath::Exp2(A));
		case EVectorVMOp::log:         return AsBits(A > 0.0f ? FMath::Loge(A) : 0.0f);
		case EVectorVMOp::log2:        return AsBits(FMath::Log2(A));
		case EVectorVMOp::sin:         return AsBits(FMath::Sin(A));
		case EVectorVMOp::cos:         return AsBits(FMath::Cos(A));
		case EVectorVMOp::tan:         return AsBits(FMath::Tan(A));
		case EVectorVMOp::asin:        return AsBits(FMath::Asin(FMath::Clamp(A, -1.0f, 1.0f)));
		case EVectorVMOp::acos:        return AsBits(Acos(A));
		case EVectorVMOp::atan:        return AsBits(FMath::Atan(A));
		case EVectorVMOp::atan2:       return AsBits(FMath::Atan2(A, B));
		case EVectorVMOp::ceil:        return AsBits(FMath::CeilToFloat(A));
		case EVectorVMOp::floor:       return AsBits(FMath::FloorToFloat(A));
		case EVectorVMOp::fmod:        return AsBits(FMath::Fmod(A, B));
		case EVectorVMOp::frac:        return AsBits(A - FMath::FloorToFloat(A));
		case EVectorVMOp::trunc:       return AsBits(FMath::TruncToFloat(A));
		case EVectorVMOp::clamp:       return AsBits(FMath::Min(FMath::Max(A, B), C));
		case EVectorVMOp::min:         return AsBits(FMath::Min(A, B));
		case EVectorVMOp::max:         return AsBits(FMath::Max(A, B));
		case EVectorVMOp::pow:         return AsBits(A > DivEpsilon ? FMath::Pow(A, B) : 0.0f);
		case EVectorVMOp::round:       return AsBits(FMath::RoundHalfToEven(A));
		case EVectorVMOp::sign:        return AsBits(A == 0.0f ? 0.0f : (A > 0.0f ? 1.0f : -1.0f));
		case EVectorVMOp::step:        return AsBits(B - A >= 0.0f ? 1.0f : 0.0f);
		case EVectorVMOp::noise:       return AsBits(0.0f);
		case EVectorVMOp::noise2D:     return AsBits(0.0f);
		case EVectorVMOp::noise3D:     return AsBits(0.0f);
		case EVectorVMOp::cmplt:       return Bool(A < B);
		case EVectorVMOp::cmple:       return Bool(A <= B);
		case EVectorVMOp::cmpgt:       return Bool(A > B);
		case EVectorVMOp::cmpge:       return Bool(A >= B);
		case EVectorVMOp::cmpeq:       return Bool(A == B);
		case EVectorVMOp::cmpneq:      return Bool(A != B);
		case EVectorVMOp::select:      return SelectBits(In[0], In[1], In[2]);
		case EVectorVMOp::addi:        return In[0] + In[1];
		case EVectorVMOp::subi:        return In[0] - In[1];
		case EVectorVMOp::muli:        return In[0] * In[1];
		case EVectorVMOp::divi:        return (uint32)SafeIntDivide(IA, IB);
		case EVectorVMOp::clampi:      return (uint32)FMath::Min(FMath::Max(IA, IB), IC);
		case EVectorVMOp::mini:        return (uint32)FMath::Min(IA, IB);
		case EVectorVMOp::maxi:        return (uint32)FMath::Max(IA, IB);
		case EVectorVMOp::absi:        return IA < 0 ? 0u - In[0] : In[0];
		case EVectorVMOp::negi:        return 0u - In[0];
		case EVectorVMOp::signi:       return IA == 0 ? 0u : (IA > 0 ? 1u : 0xFFFFFFFFu);
		case EVectorVMOp::cmplti:      return Bool(IA < IB);
		case EVectorVMOp::cmplei:      return Bool(IA <= IB);
		case EVectorVMOp::cmpgti:      return Bool(IA > IB);
		case EVectorVMOp::cmpgei:      return Bool(IA >= IB);
		case EVectorVMOp::cmpeqi:      return Bool(IA == IB);
		case EVectorVMOp::cmpneqi:     return Bool(IA != IB);
		case EVectorVMOp::bit_and:     return In[0] & In[1];
		case EVectorVMOp::bit_or:      return In[0] | In[1];
		case EVectorVMOp::bit_xor:     return In[0] ^ In[1];
		case EVectorVMOp::bit_not:     return ~In[0];
		case EVectorVMOp::bit_lshift:  return In[0] << (In[1] & 31);
		case EVectorVMOp::bit_rshift:  return (uint32)(IA >> (In[1] & 31));
		case EVectorVMOp::logic_and:   return In[0] & In[1];
		case EVectorVMOp::logic_or:    return In[0] | In[1];
		case EVectorVMOp::logic_xor:   return In[0] ^ In[1];
		case EVectorVMOp::logic_not:   return ~In[0];
		case EVectorVMOp::f2i:         return FloatToIntTruncate(A);
		case EVectorVMOp::i2f:         return AsBits((float)IA);
		case EVectorVMOp::f2b:         return Bool(A != 0.0f);
		case EVectorVMOp::b2f:         return SelectBits(In[0], AsBits(1.0f), 0u);
		case EVectorVMOp::i2b:         return Bool(IA != 0);
		case EVectorVMOp::b2i:         return SelectBits(In[0], 1u, 0u);
		case EVectorVMOp::fasi:        return In[0];
		case EVectorVMOp::iasf:        return In[0];
		default:
		{
			bOutSupported = false;
			return 0;
		}
	}
}

bool FReferenceInterpreter::Run(const FTestCase& TestCase, int32 NumInstances, FTestOutput& OutResult, FString& OutError)
{
	using namespace ReferencePrivate;

	TArray<FRefInstruction> Instructions;
	if (!Decode(TestCase.Program, Instructions, OutError))
	{
		return false;
	}

	int32 NumRegisters = 1;
	for (const FRefInstruction& Ins : Instructions)
	{
		for (const FRefOperand& Operand : Ins.Inputs)
		{
			if (!Operand.bConstant && Operand.bValid)
			{
				NumRegisters = FMath::Max(NumRegisters, (int32)Operand.Index + 1);
			}
			else if (Operand.bConstant && !TestCase.Program.Constants.IsValidIndex(Operand.Index))
			{
				OutError = FString::Printf(TEXT("constant %u is outside the constant table"), Operand.Index);
				return false;
			}
		}
		for (uint16 Out : Ins.Outputs)
		{
			if (Out != 0xFFFF)
			{
				NumRegisters = FMath::Max(NumRegisters, (int32)Out + 1);
			}
		}
	}

	const int32 NumDataSets = TestCase.Outputs.Num();
	OutResult.NumInstances = NumInstances;
	OutResult.DataSets.SetNum(NumDataSets);
	OutResult.NumOutputInstances.Init(0, NumDataSets);
	for (int32 DataSetIdx = 0; DataSetIdx < NumDataSets; ++DataSetIdx)
	{
		const FOutputLayout& Layout = TestCase.Outputs[DataSetIdx];
		FDataSetBuffers& Out = OutResult.DataSets[DataSetIdx];
		Out.Floats.SetNum(Layout.NumFloats);
		Out.Ints.SetNum(Layout.NumInts);
		Out.Halfs.SetNum(Layout.NumHalfs);
		for (TArray<uint32>& Column : Out.Floats)
		{
			Column.Init(0, NumInstances);
		}
		for (TArray<uint32>& Column : Out.Ints)
		{
			Column.Init(0, NumInstances);
		}
		for (TArray<uint16>& Column : Out.Halfs)
		{
			Column.Init(0, NumInstances);
		}
	}

	OutResult.IDs = TestCase.IDs;
	TArray<int32> SpawnBase;
	SpawnBase.Init(0, OutResult.IDs.Num());
	for (int32 DataSetIdx = 0; DataSetIdx < OutResult.IDs.Num(); ++DataSetIdx)
	{
		const FIDTables& IDs = OutResult.IDs[DataSetIdx];
		SpawnBase[DataSetIdx] = IDs.FreeIDTable.Num() - IDs.NumSpawnedIDs - NumInstances;
	}

	TArray<uint32> Registers;
	Registers.SetNumZeroed(NumRegisters);
	TArray<int32> AcquiredIndex;
	TArray<int32> NumSpawnedThisRun;
	NumSpawnedThisRun.Init(0, OutResult.IDs.Num());

	auto Read = [&](const FRefOperand& Operand) -> uint32
	{
		if (!Operand.bValid)
		{
			return 0;
		}
		return Operand.bConstant ? TestCase.Program.Constants[Operand.Index] : Registers[Operand.Index];
	};

	auto GetIDTables = [&](uint16 DataSet) -> FIDTables*
	{
		if (!OutResult.IDs.IsValidIndex(DataSet) || !OutResult.IDs[DataSet].bEnabled)
		{
			OutError = FString::Printf(TEXT("data set %u has no ID tables"), DataSet);
			return nullptr;
		}
		return &OutResult.IDs[DataSet];
	};

	for (int32 Instance = 0; Instance < NumInstances; ++Instance)
	{
		FMemory::Memzero(Registers.GetData(), Registers.Num() * sizeof(uint32));
		AcquiredIndex.Init(INDEX_NONE, NumDataSets);

		for (const FRefInstruction& Ins : Instructions)
		{
			switch (Ins.Op)
			{
				case EVectorVMOp::done:
				case EVectorVMOp::enter_stat_scope:
				case EVectorVMOp::exit_stat_scope:
				{
				} break;

				case EVectorVMOp::inputdata_float:
				case EVectorVMOp::inputdata_int32:
				case EVectorVMOp::inputdata_half:
				case EVectorVMOp::inputdata_noadvance_float:
				case EVectorVMOp::inputdata_noadvance_int32:
				case EVectorVMOp::inputdata_noadvance_half:
				{
					if (!TestCase.Inputs.IsValidIndex(Ins.DataSet))
					{
						OutError = FString::Printf(TEXT("input data set %u is missing"), Ins.DataSet);
						return false;
					}
					const FDataSetBuffers& DataSet = TestCase.Inputs[Ins.DataSet];
					const bool bNoAdvance = Ins.Op >= EVectorVMOp::inputdata_noadvance_float;
					const int32 Element = bNoAdvance ? 0 : Instance;
					const int32 Type = ((int32)Ins.Op - (int32)EVectorVMOp::inputdata_float) % 3;
					uint32 Value = 0;
					if (Type == 0 && DataSet.Floats.IsValidIndex(Ins.Aux) && DataSet.Floats[Ins.Aux].IsValidIndex(Element))
					{
						Value = DataSet.Floats[Ins.Aux][Element];
					}
					else if (Type == 1 && DataSet.Ints.IsValidIndex(Ins.Aux) && DataSet.Ints[Ins.Aux].IsValidIndex(Element))
					{
						Value = DataSet.Ints[Ins.Aux][Element];
					}
					else if (Type == 2 && DataSet.Halfs.IsValidIndex(Ins.Aux) && DataSet.Halfs[Ins.Aux].IsValidIndex(Element))
					{
						Value = AsBits(HalfToFloat(DataSet.Halfs[Ins.Aux][Element]));
					}
					else
					{
						OutError = FString::Printf(TEXT("%s reads missing column %u/%u"), GetOpName(Ins.Op), Ins.DataSet, Ins.Aux);
						return false;
					}
					Registers[Ins.Outputs[0]] = Value;
				} break;

				case EVectorVMOp::acquireindex:
				{
					const bool bKeep = (Read(Ins.Inputs[0]) & 0x80000000u) != 0;
					uint32 Index = 0xFFFFFFFFu;
					if (bKeep && OutResult.NumOutputInstances.IsValidIndex(Ins.DataSet))
					{
						Index = (uint32)OutResult.NumOutputInstances[Ins.DataSet]++;
					}
					if (AcquiredIndex.IsValidIndex(Ins.DataSet))
					{
						AcquiredIndex[Ins.DataSet] = (int32)Index;
					}
					Registers[Ins.Outputs[0]] = Index;
				} break;

				case EVectorVMOp::update_id:
				{
					FIDTables* IDs = GetIDTables(Ins.DataSet);
					if (IDs == nullptr)
					{
						return false;
					}
					const int32 ID = (int32)Read(Ins.Inputs[0]);
					const int32 Index = AcquiredIndex.IsValidIndex(Ins.DataSet) ? AcquiredIndex[Ins.DataSet] : INDEX_NONE;
					if (Index != INDEX_NONE)
					{
						if (!IDs->IDTable.IsValidIndex(ID))
						{
							OutError = FString::Printf(TEXT("update_id: ID %d is outside the ID table"), ID);
							return false;
						}
						IDs->IDTable[ID] = Index;
						IDs->MaxUsedID = FMath::Max(IDs->MaxUsedID, ID);
					}
					else
					{
						if (!IDs->FreeIDTable.IsValidIndex(IDs->NumFreeIDs))
						{
							OutError = TEXT("update_id: free ID table overflow");
							return false;
						}
						IDs->FreeIDTable[IDs->NumFreeIDs++] = ID;
					}
				} break;

				case EVectorVMOp::acquire_id:
				{
					FIDTables* IDs = GetIDTables(Ins.DataSet);
					if (IDs == nullptr)
					{
						return false;
					}
					if (IDs->NumFreeIDs <= 0)
					{
						OutError = TEXT("acquire_id: no free IDs");
						return false;
					}
					const int32 ID = IDs->FreeIDTable[--IDs->NumFreeIDs];
					const int32 SpawnSlot = SpawnBase[Ins.DataSet] + NumSpawnedThisRun[Ins.DataSet]++;
					if (!IDs->FreeIDTable.IsValidIndex(SpawnSlot))
					{
						OutError = TEXT("acquire_id: spawned ID region overflows the free ID table");
						return false;
					}
					IDs->FreeIDTable[SpawnSlot] = ID;
					++IDs->NumSpawnedIDs;
					Registers[Ins.Outputs[0]] = (uint32)ID;
					Registers[Ins.Outputs[1]] = (uint32)IDs->IDAcquireTag;
				} break;

				case EVectorVMOp::outputdata_float:
				case EVectorVMOp::outputdata_int32:
				case EVectorVMOp::outputdata_half:
				{
					const int32 Index = (int32)Read(Ins.Inputs[0]);
					const uint32 Value = Read(Ins.Inputs[1]);
					if (Index < 0)
					{
						break;
					}
					if (!OutResult.DataSets.IsValidIndex(Ins.DataSet))
					{
						OutError = FString::Printf(TEXT("output data set %u has no layout"), Ins.DataSet);
						return false;
					}
					FDataSetBuffers& Out = OutResult.DataSets[Ins.DataSet];
					bool bWritten = false;
					if (Ins.Op == EVectorVMOp::outputdata_float && Out.Floats.IsValidIndex(Ins.Aux))
					{
						Out.Floats[Ins.Aux][Index] = Value;
						bWritten = true;
					}
					else if (Ins.Op == EVectorVMOp::outputdata_int32 && Out.Ints.IsValidIndex(Ins.Aux))
					{
						Out.Ints[Ins.Aux][Index] = Value;
						bWritten = true;
					}
					else if (Ins.Op == EVectorVMOp::outputdata_half && Out.Halfs.IsValidIndex(Ins.Aux))
					{
						Out.Halfs[Ins.Aux][Index] = FloatToHalfRTNE(AsFloat(Value));
						bWritten = true;
					}
					if (!bWritten)
					{
						OutError = FString::Printf(TEXT("%s writes missing column %u/%u"), GetOpName(Ins.Op), Ins.DataSet, Ins.Aux);
						return false;
					}
				} break;

				case EVectorVMOp::exec_index:
				{
					Registers[Ins.Outputs[0]] = (uint32)Instance;
				} break;

				case EVectorVMOp::external_func_call:
				{
					const FTestExternalFunction& Function = TestCase.Program.ExternalFunctions[Ins.Aux];
					TArray<uint32, TInlineAllocator<16>> FnInputs;
					TArray<uint32, TInlineAllocator<16>> FnOutputs;
					for (const FRefOperand& Operand : Ins.Inputs)
					{
						FnInputs.Add(Read(Operand));
					}
					FnOutputs.SetNumZeroed(Function.NumOutputs);
					Function.Function(FnInputs, FnOutputs);
					for (int32 OutputIdx = 0; OutputIdx < Ins.Outputs.Num(); ++OutputIdx)
					{
						if (Ins.Outputs[OutputIdx] != 0xFFFF)
						{
							Registers[Ins.Outputs[OutputIdx]] = FnOutputs[OutputIdx];
						}
					}
				} break;

				default:
				{
					uint32 Values[3] = { 0, 0, 0 };
					for (int32 InputIdx = 0; InputIdx < Ins.Inputs.Num() && InputIdx < 3; ++InputIdx)
					{
						Values[InputIdx] = Read(Ins.Inputs[InputIdx]);
					}
					if (!EvalOp(Ins.Op, Values, Registers[Ins.Outputs[0]]))
					{
						OutError = FString::Printf(TEXT("%s has no scalar semantics in the reference"), GetOpName(Ins.Op));
						return false;
					}
				} break;
			}
		}
	}

	return true;
}

uint16 FloatToHalfRTNE(float Value)
{
	const uint32 Bits = AsBits(Value);
	const uint32 Sign = (Bits >> 16) & 0x8000u;
	const uint32 Abs = Bits & 0x7FFFFFFFu;

	if (Abs > 0x7F800000u)
	{
		return (uint16)(Sign | 0x7E00u);
	}
	if (Abs >= 0x477FF000u)
	{
		return (uint16)(Sign | 0x7C00u);
	}
	if (Abs < 0x38800000u)
	{
		// Subnormal half: scale into the 10-bit mantissa and round to nearest even.
		const float Scaled = AsFloat(Abs) * 16777216.0f;
		const uint32 Mantissa = (uint32)FMath::RoundHalfToEven(Scaled);
		return (uint16)(Sign | Mantissa);
	}

	const uint32 Exponent = (Abs >> 23) - 112;
	const uint32 Mantissa = Abs & 0x7FFFFFu;
	uint32 Half = (Exponent << 10) | (Mantissa >> 13);
	const uint32 Remainder = Mantissa & 0x1FFFu;
	if (Remainder > 0x1000u || (Remainder == 0x1000u && (Half & 1u)))
	{
		++Half;
	}
	return (uint16)(Sign | Half);
}

float HalfToFloat(uint16 Value)
{
	const uint32 Sign = ((uint32)Value & 0x8000u) << 16;
	const uint32 Exponent = ((uint32)Value >> 10) & 0x1Fu;
	const uint32 Mantissa = (uint32)Value & 0x3FFu;

	if (Exponent == 0)
	{
		const float Magnitude = (float)Mantissa / 16777216.0f;
		return Sign ? -Magnitude : Magnitude;
	}
	if (Exponent == 31)
	{
		return AsFloat(Sign | 0x7F800000u | (Mantissa << 13));
	}
	return AsFloat(Sign | ((Exponent + 112) << 23) | (Mantissa << 13));
}

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
