// Copyright Epic Games, Inc. All Rights Reserved.

#include "VectorVMIR.h"

DEFINE_LOG_CATEGORY_STATIC(LogVVMIRCodegen, Log, All);

// ---------------------------------------------------------------------------
// Phase 4 - Register allocation
// Phase 5 - Bytecode emission
// ---------------------------------------------------------------------------
//
// Design note: Phase 4 (AllocateRegisters) assigns FIrNode::AllocatedReg for EVERY node that needs a slot - including
// Literal and CbufferLoad constant ops. All constant nodes use BYTE OFFSETS (not dword indices) to match VVM's layout:
//
//   Literal node:      AllocatedReg[0] = CbufferByteSize + LiteralIndex * 4
//   CbufferLoad node:  AllocatedReg[0] = ByteOffset  (no division)
//   All other nodes:   AllocatedReg[i] = VVM register index for output i
//
// This means Phase 5 (bytecode emit) and Phase 6 (assembly, separate file) both simply read AllocatedReg without any
// additional bookkeeping. Phase 6 can determine literal vs cbuffer by comparing AllocatedReg[0] vs CbufferByteSize.

namespace
{

// ---------------------------------------------------------------------------
// Node classification helpers
// ---------------------------------------------------------------------------

// How many output slots does this node have?
int32 NumOutputsOf(const FIrNode* Node)
{
	switch (Node->Op)
	{
	case EVvmIrOp::AcquireID:
		return 2;
	case EVvmIrOp::Random2X:
		return 2;
	case EVvmIrOp::ExternalFuncCall:
		return Node->Payload.ExtFunc.NumOutputs;
	default:
		return 1;
	}
}

// True if output slot OutputIdx of Node is consumed by at least one edge.
bool IsOutputUsed(const FIrNode* Node, int32 OutputIdx)
{
	for (const FIrEdge* E = Node->FirstUse; E != nullptr; E = E->NextUse)
	{
		if ((int32)E->OutputIdx == OutputIdx)
		{
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------
// Constant table  (literal ordering for InternalConstantData output)
// ---------------------------------------------------------------------------
// VVM constant space layout (all values addressed by BYTE OFFSET):
//   bytes [0 .. CbufferByteSize-1] : cbuffer data filled at runtime
//   bytes [CbufferByteSize ..]     : literal constants (InternalConstantData order)
//
// During Phase 4, each used Literal node receives:
//   AllocatedReg[0] = CbufferByteSize + LiteralIndex * 4   (byte offset)
// Each used CbufferLoad node receives:
//   AllocatedReg[0] = ByteOffset                           (byte offset, no division)
//
// FConstantTableBuilder only tracks LiteralOrder so FillOutput can populate InternalConstantData correctly. Actual byte
// offsets are stored in AllocatedReg.

struct FConstantTableBuilder
{
	int32            CbufferByteSize = 0;
	TArray<FIrNode*> LiteralOrder;     // first-use order; index i -> byte offset CbufferByteSize + i*4

	void Init(uint32 CbufferTotalSizeBytes)
	{
		CbufferByteSize = (int32)CbufferTotalSizeBytes;
	}

	// Register a Literal node (if not already registered) and return its absolute byte offset. Also writes the byte
	// offset into Node->AllocatedReg[0].
	int32 GetOrAddLiteral(FIrNode* Node)
	{
		check(Node != nullptr);
		check(Node->Op == EVvmIrOp::Literal);
		// Already assigned?
		if (Node->AllocatedReg[0] != 0xFFFF)
		{
			return (int32)Node->AllocatedReg[0];
		}
		const int32 AbsByteOffset = CbufferByteSize + LiteralOrder.Num() * 4;
		Node->AllocatedReg[0] = (uint16)AbsByteOffset;
		LiteralOrder.Add(Node);
		return AbsByteOffset;
	}

	/** One past the last constant-table byte offset handed out (cbuffer plus literals). */
	int32 GetEndByteOffset() const
	{
		return CbufferByteSize + LiteralOrder.Num() * 4;
	}

	// Populate InternalConstantOffsets, InternalConstantData, InternalConstantTypes.
	void FillOutput(FVectorVMCompilationOutput& Out) const
	{
		const int32 N = LiteralOrder.Num();
		Out.InternalConstantOffsets.SetNum(N);
		Out.InternalConstantData.Reserve(N * 4);
		Out.InternalConstantTypes.SetNum(N);

		for (int32 i = 0; i < N; ++i)
		{
			const FIrNode* LitNode = LiteralOrder[i];
			Out.InternalConstantOffsets[i] = Out.InternalConstantData.Num();

			const uint32 Bits = LitNode->Payload.Literal.Bits;
			Out.InternalConstantData.Add((uint8)( Bits        & 0xFF));
			Out.InternalConstantData.Add((uint8)((Bits >>  8) & 0xFF));
			Out.InternalConstantData.Add((uint8)((Bits >> 16) & 0xFF));
			Out.InternalConstantData.Add((uint8)((Bits >> 24) & 0xFF));

			if (LitNode->Payload.Literal.Kind == EIrScalarKind::Float)
			{
				Out.InternalConstantTypes[i] = EVectorVMBaseTypes::Float;
			}
			else if (LitNode->Payload.Literal.Kind == EIrScalarKind::Bool)
			{
				Out.InternalConstantTypes[i] = EVectorVMBaseTypes::Bool;
			}
			else
			{
				Out.InternalConstantTypes[i] = EVectorVMBaseTypes::Int;
			}
		}
	}
};

// ---------------------------------------------------------------------------
// External function table builder
// ---------------------------------------------------------------------------

struct FExternalFuncTableBuilder
{
	TMap<FIrNode*, int32>     NodeToTableIdx;
	TArray<FCalledVMFunction> Table;

	int32 GetOrAdd(FIrNode* Node)
	{
		check(Node != nullptr);
		check(Node->Op == EVvmIrOp::ExternalFuncCall);
		if (const int32* Existing = NodeToTableIdx.Find(Node))
		{
			return *Existing;
		}
		const int32 Idx = Table.Num();
		NodeToTableIdx.Add(Node, Idx);
		Table.AddDefaulted();
		return Idx;
	}
};

// ---------------------------------------------------------------------------
// Operand encoding  (reads AllocatedReg[], set during Phase 4)
// ---------------------------------------------------------------------------

struct FOperandInfo
{
	uint16 Value       = 0xFFFF;
	bool   bIsRegister = false;
};

// Returns the VVM operand value for one output of a node.
// Constant ops return AllocatedReg[0] (set during Phase 4), bIsRegister=false. All other nodes return
// AllocatedReg[OutputIdx], bIsRegister=true.
FOperandInfo GetOperand(const FIrNode* Node, uint8 OutputIdx)
{
	FOperandInfo Info;
	if (FIrModule::IsConstantOp(Node->Op))
	{
		Info.Value       = Node->AllocatedReg[0];
		Info.bIsRegister = false;
	}
	else
	{
		Info.Value       = Node->AllocatedReg[OutputIdx];
		Info.bIsRegister = true;
	}
	return Info;
}

// Returns the operand encoding for input slot InputIdx of Consumer.
FOperandInfo GetInputOperand(const FIrNode* Consumer, int32 InputIdx)
{
	if (!Consumer->Inputs.IsValidIndex(InputIdx) || Consumer->Inputs[InputIdx] == nullptr)
	{
		return FOperandInfo{};
	}
	const FIrEdge* Edge = Consumer->Inputs[InputIdx];
	return GetOperand(Edge->Producer, Edge->OutputIdx);
}

// ---------------------------------------------------------------------------
// Bytecode emit helpers
// ---------------------------------------------------------------------------

void EmitByte(TArray<uint8>& BC, uint8 B)
{
	BC.Add(B);
}

void EmitShort(TArray<uint8>& BC, uint16 S)
{
	BC.Add((uint8)( S       & 0xFF));
	BC.Add((uint8)((S >> 8) & 0xFF));
}

void EmitOpcode(TArray<uint8>& BC, EVectorVMOp Op)
{
	EmitByte(BC, (uint8)Op);
}

// ---------------------------------------------------------------------------
// EVvmIrOp -> EVectorVMOp mapping  (non-special ops only)
// ---------------------------------------------------------------------------

bool TryMapToVvmOp(EVvmIrOp IrOp, EVectorVMOp& OutVvmOp)
{
	switch (IrOp)
	{
	// Float arithmetic
	case EVvmIrOp::FAdd:      OutVvmOp = EVectorVMOp::add;          return true;
	case EVvmIrOp::FSub:      OutVvmOp = EVectorVMOp::sub;          return true;
	case EVvmIrOp::FMul:      OutVvmOp = EVectorVMOp::mul;          return true;
	case EVvmIrOp::FDiv:      OutVvmOp = EVectorVMOp::div;          return true;
	case EVvmIrOp::FNeg:      OutVvmOp = EVectorVMOp::neg;          return true;
	case EVvmIrOp::FMod:      OutVvmOp = EVectorVMOp::fmod;         return true;
	// Int arithmetic
	case EVvmIrOp::IAdd:      OutVvmOp = EVectorVMOp::addi;         return true;
	case EVvmIrOp::ISub:      OutVvmOp = EVectorVMOp::subi;         return true;
	case EVvmIrOp::IMul:      OutVvmOp = EVectorVMOp::muli;         return true;
	case EVvmIrOp::SDiv:      OutVvmOp = EVectorVMOp::divi;         return true;
	case EVvmIrOp::SNeg:      OutVvmOp = EVectorVMOp::negi;         return true;
	// SRem/SMod, UShr, UCmp* and SmoothStep have no VVM op. The front end expands them in LowerUnsupportedScalarOps, so
	// they are deliberately unmapped here. Bitwise / logical
	case EVvmIrOp::Shl:       OutVvmOp = EVectorVMOp::bit_lshift;   return true;
	case EVvmIrOp::Shr:       OutVvmOp = EVectorVMOp::bit_rshift;   return true;
	case EVvmIrOp::BitOr:     OutVvmOp = EVectorVMOp::bit_or;       return true;
	case EVvmIrOp::BitXor:    OutVvmOp = EVectorVMOp::bit_xor;      return true;
	case EVvmIrOp::BitAnd:    OutVvmOp = EVectorVMOp::bit_and;      return true;
	case EVvmIrOp::BitNot:    OutVvmOp = EVectorVMOp::bit_not;      return true;
	case EVvmIrOp::LogAnd:    OutVvmOp = EVectorVMOp::logic_and;    return true;
	case EVvmIrOp::LogOr:     OutVvmOp = EVectorVMOp::logic_or;     return true;
	case EVvmIrOp::LogNot:    OutVvmOp = EVectorVMOp::logic_not;    return true;
	// Float comparisons
	case EVvmIrOp::FCmpEq:    OutVvmOp = EVectorVMOp::cmpeq;        return true;
	case EVvmIrOp::FCmpLt:    OutVvmOp = EVectorVMOp::cmplt;        return true;
	case EVvmIrOp::FCmpLe:    OutVvmOp = EVectorVMOp::cmple;        return true;
	case EVvmIrOp::FCmpGt:    OutVvmOp = EVectorVMOp::cmpgt;        return true;
	case EVvmIrOp::FCmpGe:    OutVvmOp = EVectorVMOp::cmpge;        return true;
	case EVvmIrOp::FUCmpNe:   OutVvmOp = EVectorVMOp::cmpneq;       return true;
	// Int comparisons
	case EVvmIrOp::ICmpEq:    OutVvmOp = EVectorVMOp::cmpeqi;       return true;
	case EVvmIrOp::ICmpNe:    OutVvmOp = EVectorVMOp::cmpneqi;      return true;
	case EVvmIrOp::SCmpLt:    OutVvmOp = EVectorVMOp::cmplti;       return true;
	case EVvmIrOp::SCmpLe:    OutVvmOp = EVectorVMOp::cmplei;       return true;
	case EVvmIrOp::SCmpGt:    OutVvmOp = EVectorVMOp::cmpgti;       return true;
	case EVvmIrOp::SCmpGe:    OutVvmOp = EVectorVMOp::cmpgei;       return true;
	case EVvmIrOp::LogCmpEq:  OutVvmOp = EVectorVMOp::cmpeqi;       return true;
	case EVvmIrOp::LogCmpNe:  OutVvmOp = EVectorVMOp::cmpneqi;      return true;
	// Conversions
	case EVvmIrOp::ConvFToS:  OutVvmOp = EVectorVMOp::f2i;          return true;
	case EVvmIrOp::ConvSToF:  OutVvmOp = EVectorVMOp::i2f;          return true;
	case EVvmIrOp::Bitcast:   OutVvmOp = EVectorVMOp::fasi;         return true;
	// Select
	case EVvmIrOp::Select:    OutVvmOp = EVectorVMOp::select;       return true;
	// Trig / transcendental
	case EVvmIrOp::Sin:       OutVvmOp = EVectorVMOp::sin;          return true;
	case EVvmIrOp::Cos:       OutVvmOp = EVectorVMOp::cos;          return true;
	case EVvmIrOp::Tan:       OutVvmOp = EVectorVMOp::tan;          return true;
	case EVvmIrOp::Asin:      OutVvmOp = EVectorVMOp::asin;         return true;
	case EVvmIrOp::Acos:      OutVvmOp = EVectorVMOp::acos;         return true;
	case EVvmIrOp::Atan:      OutVvmOp = EVectorVMOp::atan;         return true;
	case EVvmIrOp::Atan2:     OutVvmOp = EVectorVMOp::atan2;        return true;
	case EVvmIrOp::Exp:       OutVvmOp = EVectorVMOp::exp;          return true;
	case EVvmIrOp::Exp2:      OutVvmOp = EVectorVMOp::exp2;         return true;
	case EVvmIrOp::Log:       OutVvmOp = EVectorVMOp::log;          return true;
	case EVvmIrOp::Log2:      OutVvmOp = EVectorVMOp::log2;         return true;
	case EVvmIrOp::Pow:       OutVvmOp = EVectorVMOp::pow;          return true;
	case EVvmIrOp::Sqrt:      OutVvmOp = EVectorVMOp::sqrt;         return true;
	case EVvmIrOp::Rsq:       OutVvmOp = EVectorVMOp::rsq;          return true;
	// Rounding / misc float
	case EVvmIrOp::Abs:       OutVvmOp = EVectorVMOp::abs;          return true;
	case EVvmIrOp::AbsI:      OutVvmOp = EVectorVMOp::absi;         return true;
	case EVvmIrOp::Sign:      OutVvmOp = EVectorVMOp::sign;         return true;
	case EVvmIrOp::SignI:     OutVvmOp = EVectorVMOp::signi;        return true;
	case EVvmIrOp::Floor:     OutVvmOp = EVectorVMOp::floor;        return true;
	case EVvmIrOp::Ceil:      OutVvmOp = EVectorVMOp::ceil;         return true;
	case EVvmIrOp::Round:     OutVvmOp = EVectorVMOp::round;        return true;
	case EVvmIrOp::Trunc:     OutVvmOp = EVectorVMOp::trunc;        return true;
	case EVvmIrOp::Frac:      OutVvmOp = EVectorVMOp::frac;         return true;
	case EVvmIrOp::Noise:     OutVvmOp = EVectorVMOp::noise;        return true;
	case EVvmIrOp::Noise2D:   OutVvmOp = EVectorVMOp::noise2D;      return true;
	case EVvmIrOp::Noise3D:   OutVvmOp = EVectorVMOp::noise3D;      return true;
	// Float min / max / clamp
	case EVvmIrOp::FMin:      OutVvmOp = EVectorVMOp::min;          return true;
	case EVvmIrOp::FMax:      OutVvmOp = EVectorVMOp::max;          return true;
	case EVvmIrOp::FClamp:    OutVvmOp = EVectorVMOp::clamp;        return true;
	// Int min / max / clamp
	case EVvmIrOp::IMin:      OutVvmOp = EVectorVMOp::mini;         return true;
	case EVvmIrOp::IMax:      OutVvmOp = EVectorVMOp::maxi;         return true;
	case EVvmIrOp::IClamp:    OutVvmOp = EVectorVMOp::clampi;       return true;
	// Fused / lowered ops
	case EVvmIrOp::Fma:       OutVvmOp = EVectorVMOp::mad;          return true;
	case EVvmIrOp::Mad:       OutVvmOp = EVectorVMOp::mad;          return true;
	case EVvmIrOp::Mix:       OutVvmOp = EVectorVMOp::lerp;         return true;
	case EVvmIrOp::Lerp:      OutVvmOp = EVectorVMOp::lerp;         return true;
	case EVvmIrOp::Rcp:       OutVvmOp = EVectorVMOp::rcp;          return true;
	case EVvmIrOp::B2I:       OutVvmOp = EVectorVMOp::b2i;          return true;
	// Random
	case EVvmIrOp::Rand:      OutVvmOp = EVectorVMOp::random;       return true;
	case EVvmIrOp::Randomi:   OutVvmOp = EVectorVMOp::randomi;      return true;
	case EVvmIrOp::RandomAdd: OutVvmOp = EVectorVMOp::random_add;   return true;
	case EVvmIrOp::Random2X:  OutVvmOp = EVectorVMOp::random_2x;   return true;
	// Execution index  (0 inputs; no mask byte emitted)
	case EVvmIrOp::ExecIndex: OutVvmOp = EVectorVMOp::exec_index;   return true;
	default:
		return false;
	}
}

// ---------------------------------------------------------------------------
// Phase 4 - Register allocation
// ---------------------------------------------------------------------------
// Returns MaxReg: the total number of VVM temporary registers allocated. This becomes
// FVectorVMCompilationOutput::MaxTempRegistersUsed.
//
// After this function:
//  - Every non-constant node that produces a result has AllocatedReg[i] set.
//  - Every Literal node that is used has AllocatedReg[0] = byte offset in constant region.
//  - Every CbufferLoad node that is used has AllocatedReg[0] = byte offset in cbuffer.

int32 AllocateRegisters(FIrModule& Module, FConstantTableBuilder& ConstTab)
{
	ConstTab.Init(Module.CbufferTotalSizeBytes);

	TArray<uint16> FreePool;
	int32 MaxReg = 0;

	auto Alloc = [&]() -> uint16
	{
		if (FreePool.Num() > 0)
		{
			return FreePool.Pop(EAllowShrinking::No);
		}
		return (uint16)(MaxReg++);
	};

	for (FIrFunction* Func : Module.Functions)
	{
		for (FIrBlock* Block : Func->Blocks)
		{
			// Pass 1: compute last-use position (within this block) for each
			//         node that lives inside this block.
			TMap<FIrNode*, int32> LastUsePos;
			const int32 NumNodes = Block->Nodes.Num();
			for (int32 P = 0; P < NumNodes; ++P)
			{
				FIrNode* Node = Block->Nodes[P];
				// Skip dead nodes - they emit no bytecode and must not extend any producer's live range.
				if (Node->IsDead())
				{
					continue;
				}
				for (const FIrEdge* Edge : Node->Inputs)
				{
					if (Edge == nullptr)
					{
						continue;
					}
					FIrNode* Producer = Edge->Producer;
					// Constant ops and nodes from other blocks are tracked separately.
					if (FIrModule::IsConstantOp(Producer->Op))
					{
						continue;
					}
					if (Producer->Block != Block)
					{
						continue;
					}
					int32& Slot = LastUsePos.FindOrAdd(Producer, -1);
					if (P > Slot)
					{
						Slot = P;
					}
				}
			}

			// Pass 2: greedy register assignment (forward walk).
			for (int32 P = 0; P < NumNodes; ++P)
			{
				FIrNode* Node = Block->Nodes[P];

				// Dead nodes emit no bytecode - skip register allocation for them.
				if (Node->IsDead())
				{
					continue;
				}

				// Allocate constant slots for any constant-op inputs at this position. We do this in program order so
				// that literal slots are assigned in first-use order, which matches the emission walk in Phase 5.
				for (const FIrEdge* Edge : Node->Inputs)
				{
					if (Edge == nullptr)
					{
						continue;
					}
					FIrNode* Producer = Edge->Producer;
					if (Producer->Op == EVvmIrOp::Literal)
					{
						ConstTab.GetOrAddLiteral(Producer);
					}
					else if (Producer->Op == EVvmIrOp::CbufferLoad
						&& Producer->AllocatedReg[0] == 0xFFFF)
					{
						Producer->AllocatedReg[0] =
							(uint16)(Producer->Payload.CbufferLoad.ByteOffset);
					}
				}

				// Allocate output register(s) for this node.
				if (Node->Op == EVvmIrOp::ExternalFuncCall)
				{
					// Allocate a real register only for outputs that are actually consumed by downstream nodes. Unused
					// outputs stay at 0xFFFF (Unused). DCE already removed pure calls whose outputs are all dead;
					// surviving impure calls (bAlwaysLive) are kept for side effects but may still have unused
					// individual output slots.
					// Unused output slots are represented as 0xFFFF in bytecode.
					const int32 NumOut = Node->Payload.ExtFunc.NumOutputs;
					// If NumOut exceeds 8 the TInlineAllocator<8> inline slots are already exhausted; SetNum expands
					// into the heap fallback and fills new slots.
					if (NumOut > Node->AllocatedReg.Num())
					{
						Node->AllocatedReg.SetNum(NumOut, EAllowShrinking::No);
						for (int32 i = 8; i < NumOut; ++i)
						{
							Node->AllocatedReg[i] = 0xFFFF;
						}
					}
					for (int32 OutIdx = 0; OutIdx < NumOut; ++OutIdx)
					{
						if (IsOutputUsed(Node, OutIdx))
						{
							Node->AllocatedReg[OutIdx] = Alloc();
						}
					}
				}
				else if (!FIrModule::IsConstantOp(Node->Op) && Node->Kind != EIrScalarKind::Void)
				{
					const int32 NumOut = NumOutputsOf(Node);
					for (int32 OutIdx = 0; OutIdx < NumOut; ++OutIdx)
					{
						if (IsOutputUsed(Node, OutIdx) || Node->bAlwaysLive)
						{
							Node->AllocatedReg[OutIdx] = Alloc();
						}
					}
				}

				// Free registers of inputs whose last use is this position. A node may reference the same producer
				// through multiple input edges (e.g. mad(X, X, Y)). Use a small inline set to free each producer at
				// most once per node - double-freeing would put duplicate register indices into the FreePool,
				// corrupting subsequent allocations.
				TArray<FIrNode*, TInlineAllocator<4>> FreedThisNode;
				for (const FIrEdge* Edge : Node->Inputs)
				{
					if (Edge == nullptr)
					{
						continue;
					}
					FIrNode* Producer = Edge->Producer;
					if (FIrModule::IsConstantOp(Producer->Op))
					{
						continue;
					}
					if (Producer->Block != Block)
					{
						continue;
					}
					// Void-kind nodes without register outputs (stat scope, UpdateID, etc.) are skipped - except
					// ExternalFuncCall which may have real outputs.
					if (Producer->Kind == EIrScalarKind::Void
						&& Producer->Op != EVvmIrOp::ExternalFuncCall)
					{
						continue;
					}
					const int32* LastUse = LastUsePos.Find(Producer);
					if (LastUse == nullptr || *LastUse != P)
					{
						continue;
					}
					// Skip if already freed this producer for this node.
					if (FreedThisNode.Contains(Producer))
					{
						continue;
					}
					FreedThisNode.Add(Producer);
					const int32 NumOut = NumOutputsOf(Producer);
					for (int32 OutIdx = 0; OutIdx < NumOut; ++OutIdx)
					{
						if (Producer->AllocatedReg[OutIdx] != 0xFFFF)
						{
							FreePool.Push(Producer->AllocatedReg[OutIdx]);
						}
					}
				}
			}
		}
	}

	return MaxReg;
}

// ---------------------------------------------------------------------------
// Phase 5 helpers - standard op emit
// ---------------------------------------------------------------------------
// Emits: opcode(1) + [mask(1) if NumSrc>0] + srcs*(2) + dest(2). ExecIndex has NumSrc=0; no mask byte is emitted, only
// dest.

void EmitStandardOp(
	TArray<uint8>& BC,
	EVectorVMOp    VvmOp,
	FIrNode*       Node,
	uint32&        NumOps)
{
	const int32 NumSrc = Node->Inputs.Num();

	EmitOpcode(BC, VvmOp);

	if (NumSrc > 0)
	{
		EVectorVMOperandLocation Locs[3] =
		{
			EVectorVMOperandLocation::Register,
			EVectorVMOperandLocation::Register,
			EVectorVMOperandLocation::Register
		};
		for (int32 i = 0; i < NumSrc && i < 3; ++i)
		{
			const FOperandInfo Info = GetInputOperand(Node, i);
			Locs[i] = Info.bIsRegister
				? EVectorVMOperandLocation::Register
				: EVectorVMOperandLocation::Constant;
		}
		EmitByte(BC, VectorVM::CreateSrcOperandMask(Locs[0], Locs[1], Locs[2]));
	}

	for (int32 i = 0; i < NumSrc; ++i)
	{
		EmitShort(BC, GetInputOperand(Node, i).Value);
	}

	EmitShort(BC, Node->AllocatedReg[0]);
	++NumOps;
}

// ---------------------------------------------------------------------------
// Non-finite constant tracking (matches the HLSLcc backend's NonFiniteConstants)
// ---------------------------------------------------------------------------
// Records each NaN / Inf float literal the first time an emitted op reads it, so Niagara can warn and attribute it to a
// module. Literals no op reads never reach the simulation and are not recorded.

struct FNonFiniteConstantTracker
{
	TArray<FVectorVMNonFiniteConstant> Constants;
	TArray<int32>                      StatScopeStack;

	/** Called once per emitted op, after its bytecode is written. */
	void OnOpEmitted(const FIrNode* Node, uint32 OpIndex, uint8 OpCode)
	{
		if (Node->Op == EVvmIrOp::EnterStatScope)
		{
			int32 ScopeIndex = INDEX_NONE;
			if (Node->Inputs.IsValidIndex(0) && Node->Inputs[0] != nullptr && Node->Inputs[0]->Producer->Op == EVvmIrOp::Literal)
			{
				ScopeIndex = static_cast<int32>(Node->Inputs[0]->Producer->Payload.Literal.Bits);
			}
			StatScopeStack.Push(ScopeIndex);
			return;
		}
		if (Node->Op == EVvmIrOp::ExitStatScope)
		{
			if (!StatScopeStack.IsEmpty())
			{
				StatScopeStack.Pop();
			}
			return;
		}

		for (const FIrEdge* Edge : Node->Inputs)
		{
			if (Edge == nullptr)
			{
				continue;
			}
			const FIrNode* Producer = Edge->Producer;
			if (Producer->Op != EVvmIrOp::Literal || Producer->Payload.Literal.Kind != EIrScalarKind::Float)
			{
				continue;
			}
			const uint32 Bits = Producer->Payload.Literal.Bits;
			if ((Bits & 0x7F800000u) != 0x7F800000u)
			{
				continue;   // exponent not all ones: finite
			}
			float Value;
			FMemory::Memcpy(&Value, &Bits, sizeof(Value));
			const int32 TableOffset = static_cast<int32>(Producer->AllocatedReg[0]);
			const bool bAlreadyRecorded = Constants.ContainsByPredicate(
				[TableOffset](const FVectorVMNonFiniteConstant& Constant)
				{
					return Constant.ConstantTableOffset == TableOffset;
				});
			if (bAlreadyRecorded)
			{
				continue;
			}
			FVectorVMNonFiniteConstant& Constant = Constants.AddDefaulted_GetRef();
			Constant.ConstantTableOffset = TableOffset;
			Constant.FirstReadOpIndex    = static_cast<int32>(OpIndex);
			Constant.StatScopeIndex      = StatScopeStack.IsEmpty() ? INDEX_NONE : StatScopeStack.Top();
			Constant.Value               = Value;
			Constant.FirstReadOpCode     = OpCode;
		}
	}
};

// ---------------------------------------------------------------------------
// Phase 5 - Bytecode emission for one block
// ---------------------------------------------------------------------------

bool EmitBytecodeForBlock(
	FIrBlock*                  Block,
	FExternalFuncTableBuilder& ExtFuncBuilder,
	FNonFiniteConstantTracker& NonFiniteTracker,
	TArray<uint8>&             BC,
	uint32&                    NumOps,
	FString&                   OutError)
{
	for (FIrNode* Node : Block->Nodes)
	{
		// Constant ops contribute to the constant table; they never emit bytecode.
		if (FIrModule::IsConstantOp(Node->Op))
		{
			continue;
		}

		// Dead nodes should have been removed by DCE in Disconnect. Skip defensively in case any remain.
		if (Node->IsDead())
		{
			continue;
		}

		// Op index (as numbered in the assembly dump) and bytecode start of this node, for non-finite tracking below.
		const uint32 OpIndex = NumOps;
		const int32  OpStart = BC.Num();

		switch (Node->Op)
		{
		// ----------------------------------------------------------------
		// InputData  -  opcode(1) + DatasetIdx(2) + RegisterIdx(2) + Dest(2)
		// ----------------------------------------------------------------
		case EVvmIrOp::InputDataFloat:
		case EVvmIrOp::InputDataInt:
		case EVvmIrOp::InputDataHalf:
		case EVvmIrOp::InputDataNoAdvanceFloat:
		case EVvmIrOp::InputDataNoAdvanceInt:
		case EVvmIrOp::InputDataNoAdvanceHalf:
		{
			EVectorVMOp VvmOp;
			switch (Node->Op)
			{
			case EVvmIrOp::InputDataFloat:          VvmOp = EVectorVMOp::inputdata_float;           break;
			case EVvmIrOp::InputDataInt:            VvmOp = EVectorVMOp::inputdata_int32;           break;
			case EVvmIrOp::InputDataHalf:           VvmOp = EVectorVMOp::inputdata_half;            break;
			case EVvmIrOp::InputDataNoAdvanceFloat: VvmOp = EVectorVMOp::inputdata_noadvance_float; break;
			case EVvmIrOp::InputDataNoAdvanceInt:   VvmOp = EVectorVMOp::inputdata_noadvance_int32; break;
			default:                                VvmOp = EVectorVMOp::inputdata_noadvance_half;  break;
			}
			EmitOpcode(BC, VvmOp);
			EmitShort(BC, Node->Payload.DataIo.DatasetIdx);
			EmitShort(BC, Node->Payload.DataIo.RegisterIdx);
			EmitShort(BC, Node->AllocatedReg[0]);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// OutputData  -  opcode(1) + mask(1) + DatasetIdx(2)
		//               + InstanceIdx(2) + Value(2) + RegisterIdx(2)
		// Inputs: [0]=InstanceIdx (always register), [1]=Value (reg or const). mask covers only the Value operand
		// location.
		// ----------------------------------------------------------------
		case EVvmIrOp::OutputDataFloat:
		case EVvmIrOp::OutputDataInt:
		case EVvmIrOp::OutputDataHalf:
		{
			EVectorVMOp VvmOp;
			switch (Node->Op)
			{
			case EVvmIrOp::OutputDataFloat: VvmOp = EVectorVMOp::outputdata_float;  break;
			case EVvmIrOp::OutputDataInt:   VvmOp = EVectorVMOp::outputdata_int32;  break;
			default:                        VvmOp = EVectorVMOp::outputdata_half;   break;
			}
			const FOperandInfo InstanceIdx = GetInputOperand(Node, 0);
			const FOperandInfo Value       = GetInputOperand(Node, 1);
			const EVectorVMOperandLocation ValueLoc = Value.bIsRegister
				? EVectorVMOperandLocation::Register
				: EVectorVMOperandLocation::Constant;
			EmitOpcode(BC, VvmOp);
			EmitByte(BC, VectorVM::CreateSrcOperandMask(ValueLoc));
			EmitShort(BC, Node->Payload.DataIo.DatasetIdx);
			EmitShort(BC, InstanceIdx.Value);
			EmitShort(BC, Value.Value);
			EmitShort(BC, Node->Payload.DataIo.RegisterIdx);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// AcquireIndex  -  opcode(1) + mask(1) + DatasetIdx(2)
		//                 + ValidOp(2) + Dest(2)
		// Input[0] = ValidOp (reg or const).
		// ----------------------------------------------------------------
		case EVvmIrOp::AcquireIndex:
		{
			const FOperandInfo ValidOp = GetInputOperand(Node, 0);
			const EVectorVMOperandLocation ValidLoc = ValidOp.bIsRegister
				? EVectorVMOperandLocation::Register
				: EVectorVMOperandLocation::Constant;
			EmitOpcode(BC, EVectorVMOp::acquireindex);
			EmitByte(BC, VectorVM::CreateSrcOperandMask(ValidLoc));
			EmitShort(BC, Node->Payload.DataIo.DatasetIdx);
			EmitShort(BC, ValidOp.Value);
			EmitShort(BC, Node->AllocatedReg[0]);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// AcquireID  -  opcode(1) + DatasetIdx(2) + IDIndex(2) + IDTag(2)
		// No input operands. AllocatedReg[0]=IDIndex, AllocatedReg[1]=IDTag.
		// ----------------------------------------------------------------
		case EVvmIrOp::AcquireID:
		{
			EmitOpcode(BC, EVectorVMOp::acquire_id);
			EmitShort(BC, Node->Payload.DataIo.DatasetIdx);
			EmitShort(BC, Node->AllocatedReg[0]);
			EmitShort(BC, Node->AllocatedReg[1]);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// UpdateID  -  opcode(1) + DatasetIdx(2) + IDIndex(2) + InstanceIdx(2)
		// Inputs: [0]=IDIndex, [1]=InstanceIdx. No output register.
		// ----------------------------------------------------------------
		case EVvmIrOp::UpdateID:
		{
			const FOperandInfo IDIndex     = GetInputOperand(Node, 0);
			const FOperandInfo InstanceIdx = GetInputOperand(Node, 1);
			// update_id has no operand mask: both operands are always read as registers.
			if (!IDIndex.bIsRegister || !InstanceIdx.bIsRegister)
			{
				OutError = TEXT("VectorVMIRCodegen: UpdateID needs both the ID index and the instance index in registers; a constant operand would be read as a register index");
				return false;
			}
			EmitOpcode(BC, EVectorVMOp::update_id);
			EmitShort(BC, Node->Payload.DataIo.DatasetIdx);
			EmitShort(BC, IDIndex.Value);
			EmitShort(BC, InstanceIdx.Value);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// EnterStatScope  -  opcode(1) + constant-table byte offset (2)
		// Input[0] is the scope-ID literal; AllocatedReg[0] is its byte offset.
		// ----------------------------------------------------------------
		case EVvmIrOp::EnterStatScope:
		{
			uint16 ScopeByteOffset = 0;
			if (Node->Inputs.IsValidIndex(0) && Node->Inputs[0] && Node->Inputs[0]->Producer)
			{
				ScopeByteOffset = Node->Inputs[0]->Producer->AllocatedReg[0];
			}
			EmitOpcode(BC, EVectorVMOp::enter_stat_scope);
			EmitShort(BC, ScopeByteOffset);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// ExitStatScope  -  opcode(1)
		// ----------------------------------------------------------------
		case EVvmIrOp::ExitStatScope:
		{
			EmitOpcode(BC, EVectorVMOp::exit_stat_scope);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// ExternalFuncCall  -  opcode(1) + func_idx(2)
		//                     + inputs*(2) [high bit = register]
		//                     + outputs*(2)
		// Also fills the CalledVMFunctionTable entry.
		// ----------------------------------------------------------------
		case EVvmIrOp::ExternalFuncCall:
		{
			const int32 FuncIdx = ExtFuncBuilder.GetOrAdd(Node);
			// Write the assigned table index back into the payload so that Phase 6 (VectorVMIRAssembly) can read it
			// without needing its own table builder.
			Node->Payload.ExtFunc.FuncTableIdx = FuncIdx;
			const int32 NumIn   = Node->Payload.ExtFunc.NumInputs;
			const int32 NumOut  = Node->Payload.ExtFunc.NumOutputs;

			FCalledVMFunction& CalledFunc = ExtFuncBuilder.Table[FuncIdx];
			CalledFunc.Name       = Node->ExtFuncName;
			CalledFunc.NumOutputs = NumOut;
			CalledFunc.InputParamLocations.SetNum(NumIn);

			EmitOpcode(BC, EVectorVMOp::external_func_call);
			EmitShort(BC, (uint16)FuncIdx);

			for (int32 i = 0; i < NumIn; ++i)
			{
				const FOperandInfo InOp = GetInputOperand(Node, i);
				if ((InOp.Value & VVM_EXT_FUNC_INPUT_LOC_BIT) != 0)
				{
					OutError = FString::Printf(TEXT("VectorVMIRCodegen: input %d of '%s' is at %s %u, which does not fit below the external function register flag bit"),
						i, *Node->ExtFuncName, InOp.bIsRegister ? TEXT("register") : TEXT("constant byte offset"), (uint32)InOp.Value);
					return false;
				}
				// InputParamLocations[i] = true means the parameter is a constant.
				CalledFunc.InputParamLocations[i] = !InOp.bIsRegister;
				// High bit in bytecode = register (VVM_EXT_FUNC_INPUT_LOC_BIT).
				const uint16 Word = InOp.Value
					| (InOp.bIsRegister ? VVM_EXT_FUNC_INPUT_LOC_BIT : 0);
				EmitShort(BC, Word);
			}

			for (int32 i = 0; i < NumOut; ++i)
			{
				// 0xFFFF marks an unused output; anything else with the flag bit set would be rejected by the optimizer.
				if (Node->AllocatedReg[i] != 0xFFFF && (Node->AllocatedReg[i] & VVM_EXT_FUNC_INPUT_LOC_BIT) != 0)
				{
					OutError = FString::Printf(TEXT("VectorVMIRCodegen: output %d of '%s' is at register %u, which does not fit below the external function register flag bit"),
						i, *Node->ExtFuncName, Node->AllocatedReg[i]);
					return false;
				}
				EmitShort(BC, Node->AllocatedReg[i]);
			}

			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// Random2X  -  opcode(1) + mask(1) + src(2) + dest0(2) + dest1(2)
		// 1 input, 2 outputs.
		// ----------------------------------------------------------------
		case EVvmIrOp::Random2X:
		{
			const FOperandInfo Src = GetInputOperand(Node, 0);
			const EVectorVMOperandLocation SrcLoc = Src.bIsRegister
				? EVectorVMOperandLocation::Register
				: EVectorVMOperandLocation::Constant;
			EmitOpcode(BC, EVectorVMOp::random_2x);
			EmitByte(BC, VectorVM::CreateSrcOperandMask(SrcLoc));
			EmitShort(BC, Src.Value);
			EmitShort(BC, Node->AllocatedReg[0]);
			EmitShort(BC, Node->AllocatedReg[1]);
			++NumOps;
			break;
		}

		// ----------------------------------------------------------------
		// Structural ops  -  should never reach codegen.
		// ----------------------------------------------------------------
		case EVvmIrOp::Literal:
		case EVvmIrOp::CbufferLoad:
		case EVvmIrOp::Branch:
		case EVvmIrOp::Phi:
		{
			OutError = FString::Printf(TEXT("VectorVMIRCodegen: structural IR op %d reached bytecode emission"), (int32)Node->Op);
			return false;
		}

		// ----------------------------------------------------------------
		// Standard ops  (arithmetic, logic, trig, fused, conversion, random 1x,
		// exec_index).
		// Format: opcode(1) + [mask(1) if inputs>0] + srcs*(2) + dest(2). ExecIndex has 0 inputs so no mask byte is
		// emitted.
		// ----------------------------------------------------------------
		default:
		{
			EVectorVMOp VvmOp;
			if (!TryMapToVvmOp(Node->Op, VvmOp))
			{
				// Skipping the node would leave its result register unwritten, so this must fail the compile.
				OutError = FString::Printf(TEXT("VectorVMIRCodegen: no VVM op mapping for IR op %d"), (int32)Node->Op);
				return false;
			}
			if (Node->Op == EVvmIrOp::Bitcast)
			{
				VvmOp = Node->Kind == EIrScalarKind::Float ? EVectorVMOp::iasf : EVectorVMOp::fasi;
			}
			EmitStandardOp(BC, VvmOp, Node, NumOps);
			break;
		}
		}

		if (NumOps > OpIndex)
		{
			NonFiniteTracker.OnOpEmitted(Node, OpIndex, BC[OpStart]);
		}
	}
	return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

bool VectorVMIRCodegen(FIrModule& Module, FVectorVMCompilationOutput& OutOutput)
{
	FConstantTableBuilder     ConstTab;
	FExternalFuncTableBuilder ExtFuncBuilder;
	FNonFiniteConstantTracker NonFiniteTracker;

	// Phase 4: register and constant-slot allocation.
	const int32 MaxReg = AllocateRegisters(Module, ConstTab);
	OutOutput.MaxTempRegistersUsed = MaxReg;

	// Operands are encoded as uint16 and 0xFFFF marks "unassigned", so anything at or past it would wrap.
	if (MaxReg >= 0xFFFF || ConstTab.GetEndByteOffset() >= 0xFFFF)
	{
		OutOutput.Errors = FString::Printf(TEXT("VectorVMIRCodegen: operand range exceeded (%d registers, %d constant bytes)"), MaxReg, ConstTab.GetEndByteOffset());
		return false;
	}

	// Phase 5: bytecode emission.
	for (FIrFunction* Func : Module.Functions)
	{
		for (FIrBlock* Block : Func->Blocks)
		{
			if (!EmitBytecodeForBlock(Block, ExtFuncBuilder, NonFiniteTracker, OutOutput.ByteCode, OutOutput.NumOps, OutOutput.Errors))
			{
				return false;
			}
		}
	}

	// Terminate the bytecode stream with the 'done' sentinel.
	OutOutput.ByteCode.Add((uint8)EVectorVMOp::done);

	// Fill InternalConstantData (literal values) from the constant table.
	ConstTab.FillOutput(OutOutput);

	// Copy the CalledVMFunctionTable.
	OutOutput.CalledVMFunctionTable = MoveTemp(ExtFuncBuilder.Table);

	OutOutput.NonFiniteConstants = MoveTemp(NonFiniteTracker.Constants);

	// AssemblyAsString is populated separately by VectorVMIRAssembly (Phase 6).
	return true;
}
