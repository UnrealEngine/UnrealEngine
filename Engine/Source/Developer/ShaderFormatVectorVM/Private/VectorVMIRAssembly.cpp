// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMIR.h"

DEFINE_LOG_CATEGORY_STATIC(LogVVMIRAssembly, Log, All);

// ---------------------------------------------------------------------------
// Phase 6 - Assembly text generation
// ---------------------------------------------------------------------------
//
// This pass runs AFTER VectorVMIRCodegen (Phases 4+5). By the time it runs:
//   - FIrNode::AllocatedReg[i] holds the final VVM register index for output i.
//   - For Literal nodes,    AllocatedReg[0] = CbufferByteSize + LiteralIndex * 4 (byte offset).
//   - For CbufferLoad nodes, AllocatedReg[0] = ByteOffset (byte offset, no division).
//   - FVectorVMCompilationOutput::ByteCode is complete.
//
// This pass reads AllocatedReg[] and formats a human-readable assembly string. It does NOT modify ByteCode, constants,
// or the function table.

namespace
{

// ---------------------------------------------------------------------------
// Operand formatting
// ---------------------------------------------------------------------------

struct FAsmOperand
{
	uint16 Value       = 0xFFFF;
	bool   bIsRegister = false;
	bool   bIsLiteral  = false;  // true -> L[N], false -> C[N] (when !bIsRegister)
};

// Build an FAsmOperand from a node and its CbufferByteSize so the caller can determine L[] vs C[] for constant
// operands.
// AllocatedReg[0] holds the BYTE OFFSET: cbuffer slots have offset < CbufferByteSize, literals have offset >=
// CbufferByteSize.
FAsmOperand MakeAsmOperand(const FIrNode* Node, uint8 OutputIdx, int32 CbufferByteSize)
{
	FAsmOperand Op;
	if (FIrModule::IsConstantOp(Node->Op))
	{
		Op.Value       = Node->AllocatedReg[0];
		Op.bIsRegister = false;
		Op.bIsLiteral  = (Op.Value >= (uint16)CbufferByteSize);
	}
	else
	{
		Op.Value       = Node->AllocatedReg[OutputIdx];
		Op.bIsRegister = true;
		Op.bIsLiteral  = false;
	}
	return Op;
}

FAsmOperand GetInputAsmOperand(const FIrNode* Consumer, int32 InputIdx, int32 CbufferByteSize)
{
	if (!Consumer->Inputs.IsValidIndex(InputIdx) || Consumer->Inputs[InputIdx] == nullptr)
	{
		return FAsmOperand{};
	}
	const FIrEdge* Edge = Consumer->Inputs[InputIdx];
	return MakeAsmOperand(Edge->Producer, Edge->OutputIdx, CbufferByteSize);
}

// Append operand as text: R[N], L[N], or C[N].
void AppendOperand(FString& Out, const FAsmOperand& Op)
{
	if (Op.bIsRegister)
	{
		Out.Appendf(TEXT("R[%d]"), (int32)Op.Value);
	}
	else if (Op.bIsLiteral)
	{
		Out.Appendf(TEXT("L[%d]"), (int32)Op.Value);
	}
	else
	{
		Out.Appendf(TEXT("C[%d]"), (int32)Op.Value);
	}
}

// ---------------------------------------------------------------------------
// EVvmIrOp -> human-readable name
// ---------------------------------------------------------------------------

const TCHAR* IrOpName(EVvmIrOp Op)
{
	switch (Op)
	{
	case EVvmIrOp::FAdd:        return TEXT("add");
	case EVvmIrOp::FSub:        return TEXT("sub");
	case EVvmIrOp::FMul:        return TEXT("mul");
	case EVvmIrOp::FDiv:        return TEXT("div");
	case EVvmIrOp::FNeg:        return TEXT("neg");
	case EVvmIrOp::FMod:        return TEXT("fmod");
	case EVvmIrOp::IAdd:        return TEXT("addi");
	case EVvmIrOp::ISub:        return TEXT("subi");
	case EVvmIrOp::IMul:        return TEXT("muli");
	case EVvmIrOp::SDiv:        return TEXT("divi");
	case EVvmIrOp::SNeg:        return TEXT("negi");
	case EVvmIrOp::SRem:        return TEXT("divi");
	case EVvmIrOp::SMod:        return TEXT("divi");
	case EVvmIrOp::Shl:         return TEXT("bit_lshift");
	case EVvmIrOp::Shr:         return TEXT("bit_rshift");
	case EVvmIrOp::UShr:        return TEXT("bit_rshift");
	case EVvmIrOp::BitOr:       return TEXT("bit_or");
	case EVvmIrOp::BitXor:      return TEXT("bit_xor");
	case EVvmIrOp::BitAnd:      return TEXT("bit_and");
	case EVvmIrOp::BitNot:      return TEXT("bit_not");
	case EVvmIrOp::LogAnd:      return TEXT("logic_and");
	case EVvmIrOp::LogOr:       return TEXT("logic_or");
	case EVvmIrOp::LogNot:      return TEXT("logic_not");
	case EVvmIrOp::FCmpEq:      return TEXT("cmpeq");
	case EVvmIrOp::FCmpLt:      return TEXT("cmplt");
	case EVvmIrOp::FCmpLe:      return TEXT("cmple");
	case EVvmIrOp::FCmpGt:      return TEXT("cmpgt");
	case EVvmIrOp::FCmpGe:      return TEXT("cmpge");
	case EVvmIrOp::FUCmpNe:     return TEXT("cmpneq");
	case EVvmIrOp::ICmpEq:      return TEXT("cmpeqi");
	case EVvmIrOp::ICmpNe:      return TEXT("cmpneqi");
	case EVvmIrOp::SCmpLt:      return TEXT("cmplti");
	case EVvmIrOp::SCmpLe:      return TEXT("cmplei");
	case EVvmIrOp::SCmpGt:      return TEXT("cmpgti");
	case EVvmIrOp::SCmpGe:      return TEXT("cmpgei");
	case EVvmIrOp::UCmpLt:      return TEXT("cmplti");
	case EVvmIrOp::UCmpLe:      return TEXT("cmplei");
	case EVvmIrOp::UCmpGt:      return TEXT("cmpgti");
	case EVvmIrOp::UCmpGe:      return TEXT("cmpgei");
	case EVvmIrOp::LogCmpEq:    return TEXT("cmpeqi");
	case EVvmIrOp::LogCmpNe:    return TEXT("cmpneqi");
	case EVvmIrOp::ConvFToS:    return TEXT("f2i");
	case EVvmIrOp::ConvSToF:    return TEXT("i2f");
	case EVvmIrOp::Bitcast:     return TEXT("fasi");
	case EVvmIrOp::Select:      return TEXT("select");
	case EVvmIrOp::Sin:         return TEXT("sin");
	case EVvmIrOp::Cos:         return TEXT("cos");
	case EVvmIrOp::Tan:         return TEXT("tan");
	case EVvmIrOp::Asin:        return TEXT("asin");
	case EVvmIrOp::Acos:        return TEXT("acos");
	case EVvmIrOp::Atan:        return TEXT("atan");
	case EVvmIrOp::Atan2:       return TEXT("atan2");
	case EVvmIrOp::Exp:         return TEXT("exp");
	case EVvmIrOp::Exp2:        return TEXT("exp2");
	case EVvmIrOp::Log:         return TEXT("log");
	case EVvmIrOp::Log2:        return TEXT("log2");
	case EVvmIrOp::Pow:         return TEXT("pow");
	case EVvmIrOp::Sqrt:        return TEXT("sqrt");
	case EVvmIrOp::Rsq:         return TEXT("rsq");
	case EVvmIrOp::Abs:         return TEXT("abs");
	case EVvmIrOp::AbsI:        return TEXT("absi");
	case EVvmIrOp::Sign:        return TEXT("sign");
	case EVvmIrOp::SignI:       return TEXT("signi");
	case EVvmIrOp::Noise:       return TEXT("noise");
	case EVvmIrOp::Noise2D:     return TEXT("noise2D");
	case EVvmIrOp::Noise3D:     return TEXT("noise3D");
	case EVvmIrOp::Floor:       return TEXT("floor");
	case EVvmIrOp::Ceil:        return TEXT("ceil");
	case EVvmIrOp::Round:       return TEXT("round");
	case EVvmIrOp::Trunc:       return TEXT("trunc");
	case EVvmIrOp::Frac:        return TEXT("frac");
	case EVvmIrOp::FMin:        return TEXT("min");
	case EVvmIrOp::FMax:        return TEXT("max");
	case EVvmIrOp::FClamp:      return TEXT("clamp");
	case EVvmIrOp::IMin:        return TEXT("mini");
	case EVvmIrOp::IMax:        return TEXT("maxi");
	case EVvmIrOp::IClamp:      return TEXT("clampi");
	case EVvmIrOp::Fma:         return TEXT("mad");
	case EVvmIrOp::Mad:         return TEXT("mad");
	case EVvmIrOp::Mix:         return TEXT("lerp");
	case EVvmIrOp::Lerp:        return TEXT("lerp");
	case EVvmIrOp::SmoothStep:  return TEXT("lerp");
	case EVvmIrOp::Rcp:         return TEXT("rcp");
	case EVvmIrOp::B2I:         return TEXT("b2i");
	case EVvmIrOp::ExecIndex:   return TEXT("exec_index");
	case EVvmIrOp::Rand:        return TEXT("random");
	case EVvmIrOp::Randomi:     return TEXT("randomi");
	case EVvmIrOp::RandomAdd:   return TEXT("random_add");
	case EVvmIrOp::Random2X:    return TEXT("random_2x");
	default:                    return TEXT("?");
	}
}

// ---------------------------------------------------------------------------
// Assembly for one block
// ---------------------------------------------------------------------------

void BuildAssemblyForBlock(const FIrBlock* Block, int32 CbufferByteSize, int32& LineCounter, FString& Out)
{
	// Each emitted instruction is buffered in Line so we can prefix it with the line number in the format "N\t|
	// instruction\n" expected by FVVMSemanticDiff::ParseAssembly.
	FString Line;
	Line.Reserve(128);

	for (const FIrNode* Node : Block->Nodes)
	{
		if (FIrModule::IsConstantOp(Node->Op))
		{
			continue;
		}
		if (Node->IsDead())
		{
			continue;
		}

		Line.Reset();

		switch (Node->Op)
		{
		// ----------------------------------------------------------------
		// InputData  -  R[dest] = InputDataFloat(dataset, regidx);
		// ----------------------------------------------------------------
		case EVvmIrOp::InputDataFloat:
		case EVvmIrOp::InputDataInt:
		case EVvmIrOp::InputDataHalf:
		case EVvmIrOp::InputDataNoAdvanceFloat:
		case EVvmIrOp::InputDataNoAdvanceInt:
		case EVvmIrOp::InputDataNoAdvanceHalf:
		{
			const TCHAR* OpName;
			switch (Node->Op)
			{
			case EVvmIrOp::InputDataInt:            OpName = TEXT("InputDataInt");            break;
			case EVvmIrOp::InputDataHalf:           OpName = TEXT("InputDataHalf");           break;
			case EVvmIrOp::InputDataNoAdvanceFloat: OpName = TEXT("InputDataNoadvanceFloat"); break;
			case EVvmIrOp::InputDataNoAdvanceInt:   OpName = TEXT("InputDataNoadvanceInt");   break;
			case EVvmIrOp::InputDataNoAdvanceHalf:  OpName = TEXT("InputDataNoadvanceHalf");  break;
			default:                                OpName = TEXT("InputDataFloat");          break;
			}
			Line.Appendf(TEXT("R[%d] = %s(%d, %d)"),
				(int32)Node->AllocatedReg[0],
				OpName,
				(int32)Node->Payload.DataIo.DatasetIdx,
				(int32)Node->Payload.DataIo.RegisterIdx);
			break;
		}

		// ----------------------------------------------------------------
		// OutputData  -  OutputDataFloat(dataset, regidx, R[inst], <val>);
		// ----------------------------------------------------------------
		case EVvmIrOp::OutputDataFloat:
		case EVvmIrOp::OutputDataInt:
		case EVvmIrOp::OutputDataHalf:
		{
			const TCHAR* OpName;
			if (Node->Op == EVvmIrOp::OutputDataInt)
			{
				OpName = TEXT("OutputDataInt");
			}
			else if (Node->Op == EVvmIrOp::OutputDataHalf)
			{
				OpName = TEXT("OutputDataHalf");
			}
			else
			{
				OpName = TEXT("OutputDataFloat");
			}
			const FAsmOperand InstanceIdx = GetInputAsmOperand(Node, 0, CbufferByteSize);
			const FAsmOperand Value       = GetInputAsmOperand(Node, 1, CbufferByteSize);
			Line.Appendf(TEXT("%s(%d, %d, R[%d], "),
				OpName,
				(int32)Node->Payload.DataIo.DatasetIdx,
				(int32)Node->Payload.DataIo.RegisterIdx,
				(int32)InstanceIdx.Value);
			AppendOperand(Line, Value);
			Line.Append(TEXT(")"));
			break;
		}

		// ----------------------------------------------------------------
		// AcquireIndex  -  R[dest] = AcquireIndex(dataset, <validop>);
		// ----------------------------------------------------------------
		case EVvmIrOp::AcquireIndex:
		{
			const FAsmOperand ValidOp = GetInputAsmOperand(Node, 0, CbufferByteSize);
			Line.Appendf(TEXT("R[%d] = AcquireIndex(%d, "),
				(int32)Node->AllocatedReg[0],
				(int32)Node->Payload.DataIo.DatasetIdx);
			AppendOperand(Line, ValidOp);
			Line.Append(TEXT(")"));
			break;
		}

		// ----------------------------------------------------------------
		// AcquireID  -  AcquireID(dataset, R[idx], R[tag]);
		// ----------------------------------------------------------------
		case EVvmIrOp::AcquireID:
		{
			Line.Appendf(TEXT("AcquireID(%d, R[%d], R[%d])"),
				(int32)Node->Payload.DataIo.DatasetIdx,
				(int32)Node->AllocatedReg[0],
				(int32)Node->AllocatedReg[1]);
			break;
		}

		// ----------------------------------------------------------------
		// UpdateID  -  UpdateID(dataset, R[idx], R[part]);
		// ----------------------------------------------------------------
		case EVvmIrOp::UpdateID:
		{
			const FAsmOperand IDIndex     = GetInputAsmOperand(Node, 0, CbufferByteSize);
			const FAsmOperand InstanceIdx = GetInputAsmOperand(Node, 1, CbufferByteSize);
			Line.Appendf(TEXT("UpdateID(%d, R[%d], R[%d])"),
				(int32)Node->Payload.DataIo.DatasetIdx,
				(int32)IDIndex.Value,
				(int32)InstanceIdx.Value);
			break;
		}

		// ----------------------------------------------------------------
		// EnterStatScope  -  enter_stat_scope(L[N]);
		// Input[0] is the scope-ID literal; use GetInputAsmOperand to get L[N].
		// ----------------------------------------------------------------
		case EVvmIrOp::EnterStatScope:
		{
			Line.Append(TEXT("enter_stat_scope("));
			AppendOperand(Line, GetInputAsmOperand(Node, 0, CbufferByteSize));
			Line.Append(TEXT(")"));
			break;
		}

		// ----------------------------------------------------------------
		// ExitStatScope  -  exit_stat_scope();
		// ----------------------------------------------------------------
		case EVvmIrOp::ExitStatScope:
		{
			Line.Append(TEXT("exit_stat_scope()"));
			break;
		}

		// ----------------------------------------------------------------
		// ExternalFuncCall  -  FuncName[funcIdx](inputs..., outputs...);
		// ----------------------------------------------------------------
		case EVvmIrOp::ExternalFuncCall:
		{
			const int32 NumIn  = Node->Payload.ExtFunc.NumInputs;
			const int32 NumOut = Node->Payload.ExtFunc.NumOutputs;

			Line.Appendf(TEXT("%s[func%d]("),
				*Node->ExtFuncName,
				(int32)Node->Payload.ExtFunc.FuncTableIdx);

			for (int32 i = 0; i < NumIn; ++i)
			{
				if (i > 0)
				{
					Line.Append(TEXT(", "));
				}
				AppendOperand(Line, GetInputAsmOperand(Node, i, CbufferByteSize));
			}

			for (int32 i = 0; i < NumOut; ++i)
			{
				if (i > 0 || NumIn > 0)
				{
					Line.Append(TEXT(", "));
				}
				if (Node->AllocatedReg[i] == 0xFFFF)
				{
					Line.Append(TEXT("Unused"));
				}
				else
				{
					Line.Appendf(TEXT("R[%d]"), (int32)Node->AllocatedReg[i]);
				}
			}

			Line.Append(TEXT(")"));
			break;
		}

		// ----------------------------------------------------------------
		// Random2X  -  R[0], R[1] = random_2x(<src>);
		// ----------------------------------------------------------------
		case EVvmIrOp::Random2X:
		{
			const FAsmOperand Src = GetInputAsmOperand(Node, 0, CbufferByteSize);
			Line.Appendf(TEXT("R[%d], R[%d] = random_2x("),
				(int32)Node->AllocatedReg[0],
				(int32)Node->AllocatedReg[1]);
			AppendOperand(Line, Src);
			Line.Append(TEXT(")"));
			break;
		}

		// ----------------------------------------------------------------
		// Structural ops  -  should not reach assembly generation.
		// ----------------------------------------------------------------
		case EVvmIrOp::Literal:
		case EVvmIrOp::CbufferLoad:
		case EVvmIrOp::Branch:
		case EVvmIrOp::Phi:
		{
			break;
		}

		// ----------------------------------------------------------------
		// Standard ops  -  R[dest] = opname(src0, src1, ...);
		// ExecIndex: R[dest] = exec_index();
		// ----------------------------------------------------------------
		default:
		{
			const int32 NumSrc = Node->Inputs.Num();

			const TCHAR* OpName = Node->Op == EVvmIrOp::Bitcast && Node->Kind == EIrScalarKind::Float ? TEXT("iasf") : IrOpName(Node->Op);
			Line.Appendf(TEXT("R[%d] = %s("), (int32)Node->AllocatedReg[0], OpName);

			for (int32 i = 0; i < NumSrc; ++i)
			{
				if (i > 0)
				{
					Line.Append(TEXT(", "));
				}
				AppendOperand(Line, GetInputAsmOperand(Node, i, CbufferByteSize));
			}

			Line.Append(TEXT(")"));
			break;
		}
		}

		// Emit with line-number prefix: "N\t| instruction;\n"
		// This format is required by FVVMSemanticDiff::ParseAssembly.
		if (!Line.IsEmpty())
		{
			Out.Appendf(TEXT("%d\t| %s;\n"), LineCounter++, *Line);
		}
	}
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

void VectorVMIRAssembly(FIrModule& Module, FVectorVMCompilationOutput& OutOutput)
{
	const int32 CbufferByteSize = (int32)Module.CbufferTotalSizeBytes;

	FString Assembly;
	Assembly.Reserve(4096);

	// Identifies the backend in the editor's generated-code view and in debug dumps; the HLSLcc (VVM_1_0) listing has
	// no such line.
	Assembly.Append(TEXT("Compiler: VVM_DXC (DXC / SPIR-V)\n"));

	// Emit Constant Table section.
	// SemanticDiff uses literal float content (not index) for matching, so L[N] entries from different translators
	// match even when N differs.
	// Cbuffer entries (C[N]) are identified by byte-offset in the bytecode; their names are listed here for
	// readability, mirroring the DXC constant table format.
	Assembly.Append(TEXT("\n-------------------------------\n"));
	Assembly.Append(TEXT("Constant Table\n"));
	Assembly.Append(TEXT("-------------------------------\n"));

	// Emit cbuffer slot names (sorted by flat byte offset).
	{
		TArray<int32> SortedOffsets;
		Module.CbufferSlotNames.GetKeys(SortedOffsets);
		SortedOffsets.Sort();
		for (int32 Off : SortedOffsets)
		{
			Assembly.Appendf(TEXT("%d | %s\n"), Off, *Module.CbufferSlotNames[Off]);
		}
	}

	// Collect live Literal nodes from the NodePool (literals are module-level singletons, not inserted into any block).
	TArray<FIrNode*> LiteralNodes;
	for (const TUniquePtr<FIrNode>& NodePtr : Module.NodePool)
	{
		FIrNode* Node = NodePtr.Get();
		if (Node->Op == EVvmIrOp::Literal && Node->AllocatedReg[0] != 0xFFFF)
		{
			LiteralNodes.Add(Node);
		}
	}
	LiteralNodes.Sort([](const FIrNode& A, const FIrNode& B)
	{
		return A.AllocatedReg[0] < B.AllocatedReg[0];
	});
	for (FIrNode* Node : LiteralNodes)
	{
		const int32 ByteOff = (int32)Node->AllocatedReg[0];
		if (Node->Kind == EIrScalarKind::Float)
		{
			float Val;
			FMemory::Memcpy(&Val, &Node->Payload.Literal.Bits, sizeof(float));
			Assembly.Appendf(TEXT("%d | %.9g\n"), ByteOff, Val);
		}
		else if (Node->Kind == EIrScalarKind::Bool)
		{
			// Bool constants are stored as 0xFFFFFFFF (true) or 0 (false).
			const bool bTrue = (Node->Payload.Literal.Bits != 0u);
			Assembly.Appendf(TEXT("%d | %s\n"), ByteOff, bTrue ? TEXT("True") : TEXT("False"));
		}
		else
		{
			Assembly.Appendf(TEXT("%d | %d\n"), ByteOff, (int32)Node->Payload.Literal.Bits);
		}
	}
	Assembly.Append(TEXT("-------------------------------\n"));

	// Count total ops for the header (the SemanticDiff parser requires a line containing "Byte Code" before it begins
	// processing instructions).
	int32 TotalOps = 0;
	for (FIrFunction* Func : Module.Functions)
	{
		for (FIrBlock* Block : Func->Blocks)
		{
			for (FIrNode* Node : Block->Nodes)
			{
				if (!FIrModule::IsConstantOp(Node->Op) && !Node->IsDead())
				{
					TotalOps++;
				}
			}
		}
	}
	Assembly.Appendf(TEXT("Byte Code (%d Ops)\n"), TotalOps);

	int32 LineCounter = 0;
	for (FIrFunction* Func : Module.Functions)
	{
		for (FIrBlock* Block : Func->Blocks)
		{
			BuildAssemblyForBlock(Block, CbufferByteSize, LineCounter, Assembly);
		}
	}

	OutOutput.AssemblyAsString = MoveTemp(Assembly);
}
