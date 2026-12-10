// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMIR.h"
#include "VectorVMConstantFold.h"

DEFINE_LOG_CATEGORY_STATIC(LogVVMIRPasses, Log, All);

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

namespace
{

float BitsToFloat(uint32 Bits)
{
	float V;
	FMemory::Memcpy(&V, &Bits, sizeof(V));
	return V;
}

uint32 FloatToBits(float V)
{
	uint32 Bits;
	FMemory::Memcpy(&Bits, &V, sizeof(Bits));
	return Bits;
}

FIrNode* GetInputProducer(FIrNode* Node, int32 InputIdx)
{
	if (!Node->Inputs.IsValidIndex(InputIdx))
	{
		return nullptr;
	}
	FIrEdge* Edge = Node->Inputs[InputIdx];
	return Edge ? Edge->Producer : nullptr;
}

// Returns the OutputIdx of the edge at Node's InputIdx slot.
// Multi-output nodes (e.g. ExternalFuncCall) encode which output slot they produce; using 0 instead of the real index
// silently reads the wrong output.
uint8 GetInputOutputIdx(FIrNode* Node, int32 InputIdx)
{
	if (!Node->Inputs.IsValidIndex(InputIdx))
	{
		return 0;
	}
	FIrEdge* Edge = Node->Inputs[InputIdx];
	return Edge ? Edge->OutputIdx : 0;
}

bool IsLiteral(FIrNode* N)
{
	return (N != nullptr) && (N->Op == EVvmIrOp::Literal);
}

bool GetInputLiteralBits(FIrNode* Node, int32 InputIdx, uint32& OutBits)
{
	FIrNode* Producer = GetInputProducer(Node, InputIdx);
	if (!IsLiteral(Producer))
	{
		return false;
	}
	OutBits = Producer->Payload.Literal.Bits;
	return true;
}

// Return true if the node is a Literal whose float value equals Value. -0 and +0 compare equal: the folds treat them
// as the same value (see the folding policy above TryConstantFold).
bool IsLiteralFloat(FIrNode* N, float Value)
{
	if (!IsLiteral(N))
	{
		return false;
	}
	return BitsToFloat(N->Payload.Literal.Bits) == Value;
}

bool IsFiniteFloatBits(uint32 Bits)
{
	return (Bits & 0x7F800000u) != 0x7F800000u;
}

// Float ops whose result the VM computes from float inputs. Folding them is skipped when an input or the result is
// infinite or NaN: SSE and NEON disagree on NaN handling (min, max and clamp, for example), and the runtime's exp, pow
// and similar approximations stay finite where the C++ library overflows. Comparisons, select and conversions are not
// in this list: compares are IEEE-exact on every platform, select only moves bits, and the conversions have their own
// guards.
bool IsFloatArithmeticOp(EVvmIrOp Op)
{
	switch (Op)
	{
	case EVvmIrOp::FNeg:   case EVvmIrOp::Sqrt:  case EVvmIrOp::Rsq:   case EVvmIrOp::Rcp:
	case EVvmIrOp::Sin:    case EVvmIrOp::Cos:   case EVvmIrOp::Tan:   case EVvmIrOp::Asin:
	case EVvmIrOp::Acos:   case EVvmIrOp::Atan:  case EVvmIrOp::Exp:   case EVvmIrOp::Exp2:
	case EVvmIrOp::Log:    case EVvmIrOp::Log2:  case EVvmIrOp::Floor: case EVvmIrOp::Ceil:
	case EVvmIrOp::Round:  case EVvmIrOp::Trunc: case EVvmIrOp::Frac:  case EVvmIrOp::Abs:
	case EVvmIrOp::Sign:   case EVvmIrOp::FAdd:  case EVvmIrOp::FSub:  case EVvmIrOp::FMul:
	case EVvmIrOp::FDiv:   case EVvmIrOp::FMod:  case EVvmIrOp::FMin:  case EVvmIrOp::FMax:
	case EVvmIrOp::Pow:    case EVvmIrOp::Atan2: case EVvmIrOp::Fma:   case EVvmIrOp::Mad:
	case EVvmIrOp::Mix:    case EVvmIrOp::Lerp:  case EVvmIrOp::FClamp: case EVvmIrOp::SmoothStep:
		return true;
	default:
		return false;
	}
}

// Return true if the node is a Literal whose int value equals Value.
bool IsLiteralInt(FIrNode* N, int32 Value)
{
	if (!IsLiteral(N))
	{
		return false;
	}
	return (int32)N->Payload.Literal.Bits == Value;
}

// Insert Node into Block at position Pos, fixing up BlockPos on all nodes at or after Pos.
void InsertIntoBlock(FIrNode* Node, FIrBlock* Block, int32 Pos)
{
	Block->Nodes.Insert(Node, Pos);
	Node->Block = Block;
	for (int32 i = Pos; i < Block->Nodes.Num(); ++i)
	{
		Block->Nodes[i]->BlockPos = i;
	}
}

// ---------------------------------------------------------------------------
// Folding policy
// ---------------------------------------------------------------------------
// VVM_DXC compiles with "fast math": its folds and rewrites follow what a GPU compile of the same HLSL may do, and stay
// close to what HLSLcc (VVM_1_0) produces. DXC marks float math as fast unless it is `precise`, so a GPU compiler and
// driver may assume, and so does VVM_DXC:
// - The sign of zero does not matter. Folded -0 becomes +0, and x + 0 -> x, 0 - x -> -x are applied.
// - Operands are finite and not NaN. x * 0 -> 0, 0 / x -> 0, the mad zero-product and the lerp identities are applied.
// - Products and sums may be contracted and reassociated: mul + add -> mad, t * (b - a) + a -> lerp, and an add pushed
//   into a mad chain. This can change finite results in the last bits, or more where values cancel.
// - Ordered and unordered float comparisons are the same: both map to the VM's ordered compares, and both forms of !=
//   to cmpneq (see the SPIR-V comparison handling in VectorVMSpirvToIR.cpp). NaN through a comparison can therefore
//   give a different answer than IEEE would, and different answers under VVM_DXC and HLSLcc, which relax different
//   expressions.
// These run in spirv-opt (run by OptimizeSpirvForVectorVM in VectorVMDXCCompiler.cpp) as well as here.
//
// What always holds, because it is the VM's own behavior rather than an IEEE detail:
// - A folded result is what the VM computes for those inputs, including its guards: div, rcp, rsq, sqrt and pow return
//   0 near zero, and log returns 0 for x <= 0 (see VectorVMConstantFold.h). Transcendentals fold to the correctly
//   rounded value (evaluated in double), since the runtime's own approximations differ between platforms.
// - Nothing folds to or from an infinite or NaN literal (IsFloatArithmeticOp); HLSLcc keeps those out of the constant
//   table as well, and the ones that remain are reported in NonFiniteConstants.
//
// Exception: divisions are exact. Fast math would allow x / c -> x * (1 / c), which a GPU compile typically does, but
// VVM_DXC currently keeps every division a guarded VM div: it matches HLSLcc more often (HLSLcc mostly divides
// exactly; the audit of 2026-11-25 had 11 more scripts agreeing with HLSLcc), the VM's div is correctly rounded on
// both SSE (_mm_div_ps) and NEON (vdivq_f32), and the cost was about 0.04% of ops. It also keeps the guard: a
// reciprocal multiply would turn x / c with |c| <= 1e-8 into a large product where the VM returns 0. Divisions are
// marked NoContraction before spirv-opt runs (MarkDivisionsNoContraction), and this file does not rewrite them.
//
// A strict / IEEE mode (keeping -0, NaN and infinities, no reassociation) may be offered later as an option; fast math
// is the default.

// ---------------------------------------------------------------------------
// Constant folding
// ---------------------------------------------------------------------------
// Returns true and sets OutReplacement to a (possibly deduplicated) Literal node when all of Node's inputs are literals
// and the op is foldable.

bool TryConstantFold(FIrModule& Module, FIrNode* Node, FIrNode*& OutReplacement)
{
	const int32 NumInputs = Node->Inputs.Num();
	if (NumInputs < 1 || NumInputs > 3)
	{
		return false;
	}

	uint32 A = 0, B = 0, C = 0;
	if (!GetInputLiteralBits(Node, 0, A))
	{
		return false;
	}
	if (NumInputs >= 2 && !GetInputLiteralBits(Node, 1, B))
	{
		return false;
	}
	if (NumInputs >= 3 && !GetInputLiteralBits(Node, 2, C))
	{
		return false;
	}

	const float    FA = BitsToFloat(A), FB = BitsToFloat(B), FC = BitsToFloat(C);
	const int32    IA = (int32)A,       IB = (int32)B,       IC = (int32)C;
	const uint32   UA = A,              UB = B;

	uint32        ResultBits = 0;
	EIrScalarKind ResultKind = Node->Kind;
	bool          bFolded    = false;

	switch (Node->Op)
	{
	// ---- Float unary ----
	case EVvmIrOp::FNeg:     ResultBits = FloatToBits(-FA);                                                  bFolded = true; break;
	case EVvmIrOp::Sqrt:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Sqrt(FA));                 bFolded = true; break;
	case EVvmIrOp::Rsq:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Rsq(FA));                  bFolded = true; break;
	case EVvmIrOp::Rcp:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Rcp(FA));                  bFolded = true; break;
	case EVvmIrOp::Sin:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Sin(FA));                                       bFolded = true; break;
	case EVvmIrOp::Cos:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Cos(FA));                                       bFolded = true; break;
	case EVvmIrOp::Tan:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Tan(FA));                                       bFolded = true; break;
	case EVvmIrOp::Asin:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Asin(FA));                 bFolded = true; break;
	case EVvmIrOp::Acos:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Acos(FA));                 bFolded = true; break;
	case EVvmIrOp::Atan:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Atan(FA));                                      bFolded = true; break;
	case EVvmIrOp::Exp:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Exp(FA));                                       bFolded = true; break;
	case EVvmIrOp::Exp2:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Exp2(FA));                                      bFolded = true; break;
	case EVvmIrOp::Log:      ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Log(FA));                  bFolded = true; break;
	// Runtime log2 is unguarded (-inf / NaN for FA <= 0); leave those to the VM rather than fold a non-finite literal.
	case EVvmIrOp::Log2:     ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Log2(FA));                                      bFolded = (FA > 0.f); break;
	case EVvmIrOp::Floor:    ResultBits = FloatToBits(FMath::FloorToFloat(FA));                              bFolded = true; break;
	case EVvmIrOp::Ceil:     ResultBits = FloatToBits(FMath::CeilToFloat(FA));                               bFolded = true; break;
	case EVvmIrOp::Round:    ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Round(FA));                              bFolded = true; break;
	case EVvmIrOp::Trunc:    ResultBits = FloatToBits(FMath::TruncToFloat(FA));                              bFolded = true; break;
	case EVvmIrOp::Frac:     ResultBits = FloatToBits(FA - FMath::FloorToFloat(FA));                         bFolded = true; break;
	// Out-of-range and NaN float -> int conversions are UB in C++ and differ between the SSE and NEON f2i; leave them
	// to the VM.
	case EVvmIrOp::ConvFToS:
		bFolded = (FA > -2147483648.f && FA < 2147483648.f);
		if (bFolded)
		{
			ResultBits = static_cast<uint32>(static_cast<int32>(FA));
			ResultKind = EIrScalarKind::Int;
		}
		break;
	case EVvmIrOp::ConvSToF: ResultBits = FloatToBits((float)IA); ResultKind = EIrScalarKind::Float;        bFolded = true; break;

	// Abs/AbsI and Sign/SignI are separate float and integer ops, matching abs/absi and sign/signi.
	case EVvmIrOp::Abs:
		ResultBits = FloatToBits(FMath::Abs(FA));
		bFolded = true;
		break;
	case EVvmIrOp::AbsI:
		ResultBits = (uint32)UE::VectorVM::ConstantFold::AbsI(IA);
		bFolded = true;
		break;
	case EVvmIrOp::Sign:
		ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Sign(FA));
		bFolded = true;
		break;
	case EVvmIrOp::SignI:
		ResultBits = (uint32)UE::VectorVM::ConstantFold::SignI(IA);
		bFolded = true;
		break;

	// ---- Int unary ----
	case EVvmIrOp::SNeg:   ResultBits = 0u - UA;                  bFolded = true; break;
	case EVvmIrOp::BitNot: ResultBits = ~UA;                       bFolded = true; break;
	case EVvmIrOp::LogNot: ResultBits = ~UA;                       bFolded = true; break;

	// ---- Float binary ----
	case EVvmIrOp::FAdd:  ResultBits = FloatToBits(FA + FB);                                    bFolded = true; break;
	case EVvmIrOp::FSub:  ResultBits = FloatToBits(FA - FB);                                    bFolded = true; break;
	case EVvmIrOp::FMul:  ResultBits = FloatToBits(FA * FB);                                    bFolded = true; break;
	case EVvmIrOp::FDiv:  ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Div(FA, FB));   bFolded = true; break;
	// FMath::Fmod ensures on a zero divisor; leave that case to the VM.
	case EVvmIrOp::FMod:  ResultBits = FloatToBits(FMath::Fmod(FA, FB));                        bFolded = (FB != 0.f); break;
	case EVvmIrOp::FMin:  ResultBits = FloatToBits(FMath::Min(FA, FB));                         bFolded = true; break;
	case EVvmIrOp::FMax:  ResultBits = FloatToBits(FMath::Max(FA, FB));                         bFolded = true; break;
	case EVvmIrOp::Pow:   ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Pow(FA, FB));                         bFolded = true; break;
	case EVvmIrOp::Atan2: ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Atan2(FA, FB));                       bFolded = true; break;

	// Float comparisons -> int result. C++ ==, <, <=, > and >= are ordered (false for NaN) like cmpeq..cmpge, and != is
	// unordered (true for NaN) like cmpneq.
	case EVvmIrOp::FCmpEq:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA == FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;
	case EVvmIrOp::FUCmpNe: ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA != FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;
	case EVvmIrOp::FCmpLt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA <  FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;
	case EVvmIrOp::FCmpLe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA <= FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;
	case EVvmIrOp::FCmpGt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA >  FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;
	case EVvmIrOp::FCmpGe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(FA >= FB); ResultKind = EIrScalarKind::Int; bFolded = true; break;

	// ---- Int binary ----
	// Unsigned arithmetic gives the VM's two's-complement wraparound without signed-overflow UB.
	case EVvmIrOp::IAdd:    ResultBits = UA + UB;                                                      bFolded = true; break;
	case EVvmIrOp::ISub:    ResultBits = UA - UB;                                                      bFolded = true; break;
	case EVvmIrOp::IMul:    ResultBits = UA * UB;                                                      bFolded = true; break;
	case EVvmIrOp::SDiv:    ResultBits = (uint32)UE::VectorVM::ConstantFold::DivI(IA, IB);            bFolded = true; break;
	case EVvmIrOp::SRem:    ResultBits = (uint32)UE::VectorVM::ConstantFold::RemI(IA, IB);            bFolded = true; break;
	case EVvmIrOp::SMod:
	{
		// GLSL modulo: floored (sign follows divisor).
		if (IB != 0)
		{
			const int32 R = UE::VectorVM::ConstantFold::RemI(IA, IB);
			ResultBits = (uint32)(R + (((R != 0) && ((R ^ IB) < 0)) ? IB : 0));
		}
		bFolded = true;
		break;
	}
	case EVvmIrOp::Shl:     ResultBits = (UA << (UB & 31u));                                           bFolded = true; break;
	// bit_rshift is an arithmetic shift at runtime (VVMIntRShift).
	case EVvmIrOp::Shr:     ResultBits = static_cast<uint32>(IA >> (UB & 31u));                        bFolded = true; break;
	case EVvmIrOp::UShr:    ResultBits = (UA >> (UB & 31u));                                           bFolded = true; break;
	case EVvmIrOp::BitOr:   ResultBits = UA | UB;                                                      bFolded = true; break;
	case EVvmIrOp::BitXor:  ResultBits = UA ^ UB;                                                      bFolded = true; break;
	case EVvmIrOp::BitAnd:  ResultBits = UA & UB;                                                      bFolded = true; break;
	case EVvmIrOp::LogAnd:  ResultBits = UA & UB;                                                      bFolded = true; break;
	case EVvmIrOp::LogOr:   ResultBits = UA | UB;                                                      bFolded = true; break;
	case EVvmIrOp::LogCmpEq: ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA == UB);             bFolded = true; break;
	case EVvmIrOp::LogCmpNe: ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA != UB);             bFolded = true; break;

	// Int comparisons
	case EVvmIrOp::ICmpEq:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA == IB); bFolded = true; break;
	case EVvmIrOp::ICmpNe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA != IB); bFolded = true; break;
	case EVvmIrOp::SCmpLt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA <  IB); bFolded = true; break;
	case EVvmIrOp::SCmpLe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA <= IB); bFolded = true; break;
	case EVvmIrOp::SCmpGt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA >  IB); bFolded = true; break;
	case EVvmIrOp::SCmpGe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(IA >= IB); bFolded = true; break;
	case EVvmIrOp::UCmpLt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA <  UB); bFolded = true; break;
	case EVvmIrOp::UCmpLe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA <= UB); bFolded = true; break;
	case EVvmIrOp::UCmpGt:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA >  UB); bFolded = true; break;
	case EVvmIrOp::UCmpGe:  ResultBits = UE::VectorVM::ConstantFold::BoolMask(UA >= UB); bFolded = true; break;

	// ---- Int min/max ----
	case EVvmIrOp::IMin: ResultBits = (uint32)FMath::Min(IA, IB); bFolded = true; break;
	case EVvmIrOp::IMax: ResultBits = (uint32)FMath::Max(IA, IB); bFolded = true; break;

	// ---- Float ternary ----
	case EVvmIrOp::Fma:
	case EVvmIrOp::Mad:    ResultBits = FloatToBits(FA * FB + FC);                           bFolded = true; break;

	// Mix/Lerp: inputs [a, b, t]
	case EVvmIrOp::Mix:
	case EVvmIrOp::Lerp:   ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Lerp(FA, FB, FC));             bFolded = true; break;

	case EVvmIrOp::FClamp: ResultBits = FloatToBits(UE::VectorVM::ConstantFold::Clamp(FA, FB, FC));              bFolded = true; break;
	case EVvmIrOp::IClamp: ResultBits = (uint32)UE::VectorVM::ConstantFold::ClampI(IA, IB, IC);                   bFolded = true; break;

	case EVvmIrOp::SmoothStep:
	{
		// smoothstep(edge0, edge1, x): t = saturate((x-edge0)/(edge1-edge0)); t^2(3-2t)
		const float Denom = FB - FA;
		if (Denom != 0.f)
		{
			float T = FMath::Clamp((FC - FA) / Denom, 0.f, 1.f);
			ResultBits = FloatToBits(T * T * (3.f - 2.f * T));
		}
		bFolded = true;
		break;
	}

	// Select: inputs [cond, true_val, false_val]
	case EVvmIrOp::Select:
	{
		if (NumInputs == 3)
		{
			ResultBits = (A != 0u) ? B : C;
			bFolded = true;
		}
		break;
	}

	default:
		break;
	}

	if (!bFolded)
	{
		return false;
	}

	// Never fold to, or from, an infinite or NaN value (see IsFloatArithmeticOp); the VM computes those.
	if (IsFloatArithmeticOp(Node->Op))
	{
		const uint32 InputBits[3] = {A, B, C};
		for (int32 i = 0; i < NumInputs && i < 3; ++i)
		{
			if (!IsFiniteFloatBits(InputBits[i]))
			{
				return false;
			}
		}
		if (!IsFiniteFloatBits(ResultBits))
		{
			return false;
		}
	}

	// Fold -0 to +0. The sign of zero is not preserved (see the folding policy above TryConstantFold), and one zero
	// literal keeps the literal-identity folds such as select(cond, -0, +0) -> +0 simple.
	if (ResultKind == EIrScalarKind::Float && ResultBits == 0x80000000u)
	{
		ResultBits = 0u;
	}

	OutReplacement = Module.MakeLiteral(ResultKind, ResultBits);
	return true;
}

// ---------------------------------------------------------------------------
// Identity folding
// ---------------------------------------------------------------------------
// Returns the node that should replace Node if an identity pattern matches, or nullptr if no fold applies. The
// replacement is always an *existing* node (one of Node's inputs or a module-level literal).

// Returns the index of the input slot whose producer should replace Node, or -1 if no identity fold applies. Using an
// index rather than a node pointer preserves the correct OutputIdx for multi-output producers (e.g. ExternalFuncCall).
int32 TryIdentityFoldInputIdx(FIrNode* Node)
{
	switch (Node->Op)
	{
	case EVvmIrOp::FMul:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralFloat(In0, 1.f))
		{
			return 1;   // 1.0 * x = x
		}
		if (IsLiteralFloat(In1, 1.f))
		{
			return 0;   // x * 1.0 = x
		}
		if (IsLiteralFloat(In0, 0.f))
		{
			return 0;   // 0.0 * x = 0.0  (keep the literal itself)
		}
		if (IsLiteralFloat(In1, 0.f))
		{
			return 1;   // x * 0.0 = 0.0
		}
		break;
	}
	case EVvmIrOp::FAdd:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralFloat(In0, 0.f))
		{
			return 1;   // 0.0 + x = x
		}
		if (IsLiteralFloat(In1, 0.f))
		{
			return 0;   // x + 0.0 = x
		}
		break;
	}
	case EVvmIrOp::FSub:
	{
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralFloat(In1, 0.f))
		{
			return 0;  // x - 0.0 = x
		}
		break;
	}
	case EVvmIrOp::FDiv:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralFloat(In1, 1.f))
		{
			return 0;  // x / 1.0 = x
		}
		if (IsLiteralFloat(In0, 0.f))
		{
			return 0;  // 0.0 / x = 0.0: the guarded divide returns 0 for tiny x, and the policy assumes x is not NaN
		}
		break;
	}
	case EVvmIrOp::Fma:
	case EVvmIrOp::Mad:
	{
		// inputs: [a, b, c]  ->  a*b + c
		FIrNode* In0 = GetInputProducer(Node, 0);  // a
		FIrNode* In1 = GetInputProducer(Node, 1);  // b
		FIrNode* In2 = GetInputProducer(Node, 2);  // c (addend)
		if (IsLiteralFloat(In0, 0.f) || IsLiteralFloat(In1, 0.f))
		{
			return 2;   // 0*b + c = c  or  a*0 + c = c
		}
		if (IsLiteralFloat(In0, 1.f) && IsLiteralFloat(In2, 0.f))
		{
			return 1;   // 1*b + 0 = b
		}
		if (IsLiteralFloat(In1, 1.f) && IsLiteralFloat(In2, 0.f))
		{
			return 0;   // a*1 + 0 = a
		}
		break;
	}
	case EVvmIrOp::IAdd:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralInt(In0, 0))
		{
			return 1;
		}
		if (IsLiteralInt(In1, 0))
		{
			return 0;
		}
		break;
	}
	case EVvmIrOp::ISub:
	{
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralInt(In1, 0))
		{
			return 0;
		}
		break;
	}
	case EVvmIrOp::IMul:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteralInt(In0, 1))
		{
			return 1;
		}
		if (IsLiteralInt(In1, 1))
		{
			return 0;
		}
		if (IsLiteralInt(In0, 0))
		{
			return 0;
		}
		if (IsLiteralInt(In1, 0))
		{
			return 1;
		}
		break;
	}
	case EVvmIrOp::Lerp:
	case EVvmIrOp::Mix:
	{
		// lerp(x, x, T) -> x  when A and B come from the same producer/output.
		// MakeLiteral deduplication ensures lerp(lit(0), lit(0), T) is caught here.
		FIrEdge* EdgeA = Node->Inputs.IsValidIndex(0) ? Node->Inputs[0] : nullptr;
		FIrEdge* EdgeB = Node->Inputs.IsValidIndex(1) ? Node->Inputs[1] : nullptr;
		if (EdgeA && EdgeB
		    && EdgeA->Producer  == EdgeB->Producer
		    && EdgeA->OutputIdx == EdgeB->OutputIdx)
		{
			return 0;  // lerp(x, x, T) = x; return A (= B)
		}
		// lerp(a, b, 0.0) = a; lerp(a, b, 1.0) = b
		FIrNode* T = GetInputProducer(Node, 2);
		if (IsLiteralFloat(T, 0.f))
		{
			return 0;
		}
		if (IsLiteralFloat(T, 1.f))
		{
			return 1;
		}
		break;
	}
	case EVvmIrOp::LogAnd:
	{
		// logic_and(1, x) = x; logic_and(x, 1) = x
		// logic_and(0, x) = 0; logic_and(x, 0) = 0
		FIrNode* In0 = GetInputProducer(Node, 0);
		FIrNode* In1 = GetInputProducer(Node, 1);
		if (IsLiteral(In0))
		{
			return IsLiteralInt(In0, 0) ? 0 : 1; // 0 AND x->keep zero lit, nonzero AND x = x
		}
		else if (IsLiteral(In1))
		{
			return IsLiteralInt(In1, 0) ? 1 : 0; // x AND 0-> keep zero lit, x AND nonzero = x
		}
		break;
	}
	case EVvmIrOp::Select:
	{
		// select(cond, x, x) -> x  when TrueVal and FalseVal are the same node/output.
		// Literal deduplication guarantees identical literals share one node, so select(cond, lit(0), lit(0)) is caught
		// here without extra literal checks.
		FIrEdge* TrueEdge = Node->Inputs.IsValidIndex(1) ? Node->Inputs[1] : nullptr;
		FIrEdge* FalseEdge = Node->Inputs.IsValidIndex(2) ? Node->Inputs[2] : nullptr;
		if (TrueEdge && FalseEdge
			&& TrueEdge->Producer == FalseEdge->Producer
			&& TrueEdge->OutputIdx == FalseEdge->OutputIdx)
		{
			return 1;  // both branches produce the same value; use TrueVal (= FalseVal)
		}
		FIrNode* In0 = GetInputProducer(Node, 0);
		if (IsLiteral(In0))
		{
			return IsLiteralInt(In0, 0) ? 2 : 1;
		}
		break;
	}
	default:
		break;
	}
	return -1;
}

// ---------------------------------------------------------------------------
// Operator lowering (in-place or replacement)
// ---------------------------------------------------------------------------
// Returns a replacement node if the lowering produces a new node, or nullptr if the lowering was performed in-place (op
// changed on Node itself) or if no lowering applies.

FIrNode* TryLower(FIrModule& Module, FIrNode* Node)
{
	switch (Node->Op)
	{
	// GLSLstd450FMix -> Lerp: identical inputs and semantics; rename in-place.
	case EVvmIrOp::Mix:
	{
		Node->Op = EVvmIrOp::Lerp;
		return nullptr;
	}

	// FSub(0.0, x) -> FNeg(x)
	case EVvmIrOp::FSub:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		if (!IsLiteralFloat(In0, 0.f))
		{
			return nullptr;
		}
		FIrNode* X = GetInputProducer(Node, 1);
		if (!X)
		{
			return nullptr;
		}
		FIrNode* Neg = Module.MakeNode(EVvmIrOp::FNeg, EIrScalarKind::Float, 0, false);
		Neg->Inputs.SetNum(1);
		Module.Connect(X, GetInputOutputIdx(Node, 1), Neg, 0);
		return Neg;
	}

	// FDiv(1.0, x) -> Rcp(x). Both are the same guarded, exactly rounded division at runtime. FDiv(x, c) is not turned
	// into FMul(x, 1 / c): divisions stay exact (see the folding policy).
	case EVvmIrOp::FDiv:
	{
		FIrNode* In0 = GetInputProducer(Node, 0);
		if (!IsLiteralFloat(In0, 1.f))
		{
			return nullptr;
		}
		FIrNode* X = GetInputProducer(Node, 1);
		if (!X)
		{
			return nullptr;
		}
		FIrNode* Rcp = Module.MakeNode(EVvmIrOp::Rcp, EIrScalarKind::Float, 0, false);
		Rcp->Inputs.SetNum(1);
		Module.Connect(X, GetInputOutputIdx(Node, 1), Rcp, 0);
		return Rcp;
	}

	// Select(cond, Lit_1_int, Lit_0_int) -> B2I(cond)
	case EVvmIrOp::Select:
	{
		if (Node->Kind != EIrScalarKind::Int)
		{
			return nullptr;
		}
		FIrNode* TrueVal  = GetInputProducer(Node, 1);
		FIrNode* FalseVal = GetInputProducer(Node, 2);
		if (!IsLiteralInt(TrueVal, 1) || !IsLiteralInt(FalseVal, 0))
		{
			return nullptr;
		}
		FIrNode* Cond = GetInputProducer(Node, 0);
		if (!Cond)
		{
			return nullptr;
		}
		FIrNode* B2I = Module.MakeNode(EVvmIrOp::B2I, EIrScalarKind::Int, 0, false);
		B2I->Inputs.SetNum(1);
		Module.Connect(Cond, GetInputOutputIdx(Node, 0), B2I, 0);
		return B2I;
	}

	default:
		break;
	}
	return nullptr;
}

// ---------------------------------------------------------------------------
// Fusion: FAdd(FMul(a,b), c)  ->  Mad(a, b, c)
// ---------------------------------------------------------------------------
// Returns the new Mad node if fusion applies, or nullptr. The VM's mad rounds the product on SSE, so this gives the same
// result there; NEON fuses it, which can differ in the last bit (DXC's FMA pass already makes the same trade).
// The caller is responsible for calling ReplaceAllUsesWith and inserting the returned node into the block.

FIrNode* TryFuseMulAdd(FIrModule& Module, FIrNode* Node)
{
	if (Node->Op != EVvmIrOp::FAdd || Node->Inputs.Num() != 2)
	{
		return nullptr;
	}

	FIrNode* In0 = GetInputProducer(Node, 0);
	FIrNode* In1 = GetInputProducer(Node, 1);

	// Pick which side is the FMul (must have exactly one use so it is safe to fuse).
	FIrNode* MulNode    = nullptr;
	FIrNode* AddendNode = nullptr;
	int32    AddendFAddInputIdx = -1;

	if (In0 && In0->Op == EVvmIrOp::FMul && In0->UseCount() == 1)
	{
		MulNode             = In0;
		AddendNode          = In1;
		AddendFAddInputIdx  = 1;
	}
	else if (In1 && In1->Op == EVvmIrOp::FMul && In1->UseCount() == 1)
	{
		MulNode             = In1;
		AddendNode          = In0;
		AddendFAddInputIdx  = 0;
	}

	if (!MulNode || !AddendNode)
	{
		return nullptr;
	}

	FIrNode* MulA = GetInputProducer(MulNode, 0);
	FIrNode* MulB = GetInputProducer(MulNode, 1);
	if (!MulA || !MulB)
	{
		return nullptr;
	}

	// Preserve the original output-slot indices so multi-output nodes (e.g. ExternalFuncCall) keep their correct slot
	// rather than always using slot 0.
	const uint8 AddendOutputIdx = GetInputOutputIdx(Node,    AddendFAddInputIdx);
	const uint8 MulAOutputIdx   = GetInputOutputIdx(MulNode, 0);
	const uint8 MulBOutputIdx   = GetInputOutputIdx(MulNode, 1);

	// Build Mad(MulA, MulB, Addend).
	FIrNode* Mad = Module.MakeNode(EVvmIrOp::Mad, EIrScalarKind::Float, 0, false);
	Mad->Inputs.SetNum(3);
	Module.Connect(MulA,       MulAOutputIdx,   Mad, 0);
	Module.Connect(MulB,       MulBOutputIdx,   Mad, 1);
	Module.Connect(AddendNode, AddendOutputIdx, Mad, 2);
	return Mad;
}

// ---------------------------------------------------------------------------
// Fusion: Fma(t, FSub(b,a), a)  ->  Lerp(a, b, t)
// ---------------------------------------------------------------------------
// Matches the pattern where a GLSLstd450Fma encodes a lerp operation:
//   t * (b - a) + a  =  mix(a, b, t)
// FSub must have exactly one use (consumed only by this Fma) to be safe to remove.

FIrNode* TryFuseFmaToLerp(FIrModule& Module, FIrNode* Node)
{
	if (Node->Op != EVvmIrOp::Fma || Node->Inputs.Num() != 3)
	{
		return nullptr;
	}

	// Fma inputs: [a=t, b=sub, c=a_base]
	FIrNode* T      = GetInputProducer(Node, 0);  // mixing factor
	FIrNode* SubNode = GetInputProducer(Node, 1); // must be FSub(b, a_base)
	FIrNode* ABase  = GetInputProducer(Node, 2);  // the 'a' in lerp(a,b,t)

	if (!SubNode || SubNode->Op != EVvmIrOp::FSub || SubNode->UseCount() != 1)
	{
		return nullptr;
	}
	if (!T || !ABase)
	{
		return nullptr;
	}

	// FSub inputs: [b_val, a_sub]. The subtracted term must match ABase.
	FIrNode* BVal  = GetInputProducer(SubNode, 0);
	FIrNode* ASub  = GetInputProducer(SubNode, 1);  // must equal ABase

	// Multi-output producers (e.g. external function calls) need the output slot compared too.
	const uint8 ABaseOutputIdx = GetInputOutputIdx(Node,    2);
	if (ASub != ABase || GetInputOutputIdx(SubNode, 1) != ABaseOutputIdx)
	{
		return nullptr;
	}

	// Build Lerp(a, b, t) - inputs [a, b, t] matching EVvmIrOp::Mix/Lerp convention.
	const uint8 BValOutputIdx  = GetInputOutputIdx(SubNode, 0);
	const uint8 TOutputIdx     = GetInputOutputIdx(Node,    0);

	FIrNode* Lerp = Module.MakeNode(EVvmIrOp::Lerp, EIrScalarKind::Float, 0, false);
	Lerp->Inputs.SetNum(3);
	Module.Connect(ABase, ABaseOutputIdx, Lerp, 0);  // a
	Module.Connect(BVal,  BValOutputIdx,  Lerp, 1);  // b
	Module.Connect(T,     TOutputIdx,     Lerp, 2);  // t
	return Lerp;
}

// ---------------------------------------------------------------------------
// Fusion: FAdd(Fma(a,b,c), K)  ->  Fma(a,b, FAdd(c,K))  (push constant deeper)
// ---------------------------------------------------------------------------
// Enables TryFuseMulAdd in a subsequent pass when c is a single-use FMul:
//   FAdd(Fma(a,b,FMul(c,d)), K)  ->  Fma(a,b, FAdd(FMul(c,d),K))
//   -> next pass: TryFuseMulAdd on FAdd(FMul,K)  ->  Mad(c,d,K)
//   -> net result: Fma(a,b,Mad(c,d,K))  saving 1 instruction vs the trailing add.
// Only fires when the Fma's addend (slot 2) is itself a single-use FMul or Fma, so the pushdown is guaranteed to be
// productive (will reach a fusable FMul). Creates NewAdd and inserts it into Block before Node; returns the new Fma.

FIrNode* TryPushAddIntoFmaChain(FIrModule& Module, FIrNode* Node, FIrBlock* Block)
{
	if (Node->Op != EVvmIrOp::FAdd || Node->Inputs.Num() != 2)
	{
		return nullptr;
	}

	FIrNode* In0 = GetInputProducer(Node, 0);
	FIrNode* In1 = GetInputProducer(Node, 1);
	if (!In0 || !In1)
	{
		return nullptr;
	}

	auto IsFmaOp = [](const FIrNode* N)
	{
		return N->Op == EVvmIrOp::Fma || N->Op == EVvmIrOp::Mad;
	};

	// Identify the single-use Fma input and the non-FMul "other" input.
	FIrNode* FmaNode = nullptr;
	FIrNode* Other   = nullptr;
	int32    OtherFAddInputIdx = -1;

	if (IsFmaOp(In0) && In0->UseCount() == 1 && In1->Op != EVvmIrOp::FMul)
	{
		FmaNode            = In0;
		Other              = In1;
		OtherFAddInputIdx  = 1;
	}
	else if (IsFmaOp(In1) && In1->UseCount() == 1 && In0->Op != EVvmIrOp::FMul)
	{
		FmaNode            = In1;
		Other              = In0;
		OtherFAddInputIdx  = 0;
	}
	else
	{
		return nullptr;
	}

	FIrNode* FmaA = GetInputProducer(FmaNode, 0);
	FIrNode* FmaB = GetInputProducer(FmaNode, 1);
	FIrNode* FmaC = GetInputProducer(FmaNode, 2);
	if (!FmaA || !FmaB || !FmaC)
	{
		return nullptr;
	}

	// Only productive when FmaC is a single-use FMul (directly fusable in next pass) or a single-use Fma (can push
	// further until reaching an FMul).
	const bool bFmaCIsSingleUseFMul = (FmaC->Op == EVvmIrOp::FMul && FmaC->UseCount() == 1);
	const bool bFmaCIsSingleUseFma  = (IsFmaOp(FmaC) && FmaC->UseCount() == 1);
	if (!bFmaCIsSingleUseFMul && !bFmaCIsSingleUseFma)
	{
		return nullptr;
	}

	// Preserve output-slot indices for all rewired edges (multi-output nodes such as ExternalFuncCall encode which slot
	// they produce in the edge's OutputIdx field).
	const uint8 FmaAOutputIdx  = GetInputOutputIdx(FmaNode, 0);
	const uint8 FmaBOutputIdx  = GetInputOutputIdx(FmaNode, 1);
	const uint8 FmaCOutputIdx  = GetInputOutputIdx(FmaNode, 2);
	const uint8 OtherOutputIdx = GetInputOutputIdx(Node, OtherFAddInputIdx);

	// Build FAdd(FmaC, Other) and insert it into the block before Node.
	FIrNode* NewAdd = Module.MakeNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false);
	NewAdd->Inputs.SetNum(2);
	Module.Connect(FmaC,  FmaCOutputIdx,  NewAdd, 0);
	Module.Connect(Other, OtherOutputIdx, NewAdd, 1);
	InsertIntoBlock(NewAdd, Block, Node->BlockPos);

	// Build Fma(FmaA, FmaB, NewAdd) - Node->BlockPos shifted by the NewAdd insert.
	FIrNode* NewFma = Module.MakeNode(FmaNode->Op, EIrScalarKind::Float, 0, false);
	NewFma->Inputs.SetNum(3);
	Module.Connect(FmaA,   FmaAOutputIdx, NewFma, 0);
	Module.Connect(FmaB,   FmaBOutputIdx, NewFma, 1);
	Module.Connect(NewAdd, 0,             NewFma, 2);
	return NewFma;
}

// ---------------------------------------------------------------------------
// Stat scope removal
// The VM runtime treats enter_stat_scope / exit_stat_scope as no-ops, and the Niagara compile asks the optimizer to
// omit them, so the markers never reach the program that runs. Removing them before the passes means no pass has to
// treat them as barriers. Each node keeps the scope it was written in (FIrNode::StatScopeIdx); the non-finite constant
// warning reads it to name the module.
// ---------------------------------------------------------------------------

static void RemoveStatScopes(FIrModule& Module)
{
	TArray<int32> ScopeStack;
	for (FIrBlock* Block : Module.EntryFunction->Blocks)
	{
		if (!Block)
		{
			continue;
		}
		TArray<FIrNode*> Markers;
		for (FIrNode* Node : Block->Nodes)
		{
			if (Node->Op == EVvmIrOp::EnterStatScope)
			{
				int32 ScopeIdx = INDEX_NONE;
				if (Node->Inputs.IsValidIndex(0) && Node->Inputs[0] != nullptr && Node->Inputs[0]->Producer->Op == EVvmIrOp::Literal)
				{
					ScopeIdx = static_cast<int32>(Node->Inputs[0]->Producer->Payload.Literal.Bits);
				}
				ScopeStack.Push(ScopeIdx);
				Markers.Add(Node);
			}
			else if (Node->Op == EVvmIrOp::ExitStatScope)
			{
				if (!ScopeStack.IsEmpty())
				{
					ScopeStack.Pop();
				}
				Markers.Add(Node);
			}
			else
			{
				Node->StatScopeIdx = ScopeStack.IsEmpty() ? INDEX_NONE : ScopeStack.Top();
			}
		}
		for (FIrNode* Marker : Markers)
		{
			Marker->bAlwaysLive = false;
		}
		Module.DisconnectRecursive(Markers);
	}
}

void RunPassesOnBlock(FIrModule& Module, FIrBlock* Block)
{
	// Iterate until no pass fires - some rewrites (e.g. TryPushAddIntoFmaChain) create new nodes that enable further
	// fusions in the next iteration.
	bool bChanged = true;
	while (bChanged)
	{
		bChanged = false;

		// Snapshot the node list. DCE triggered by ReplaceAllUsesWith may shrink Block->Nodes during iteration, so we
		// work from a stable copy.
		TArray<FIrNode*> WorkList;
		WorkList.Reserve(Block->Nodes.Num());
		for (FIrNode* N : Block->Nodes)
		{
			WorkList.Add(N);
		}

		for (FIrNode* Node : WorkList)
		{
			// Skip if already removed from the block by an earlier DCE cascade.
			if (Node->Block == nullptr)
			{
				continue;
			}
			Module.CurrentStatScopeIdx = Node->StatScopeIdx;

			// Literal and CbufferLoad nodes have no computable inputs - skip them.
			if (FIrModule::IsConstantOp(Node->Op))
			{
				continue;
			}

			// 1. Constant fold - all inputs are literals.
			{
				FIrNode* Replacement = nullptr;
				if (TryConstantFold(Module, Node, Replacement))
				{
					Module.ReplaceAllUsesWith(Node, Replacement);
					bChanged = true;
					continue;
				}
			}

			// 2. Identity fold - some inputs are identity literals.
			// Use the input slot index to retrieve producer + OutputIdx from the actual edge, preserving the correct
			// output slot for multi-output producers such as ExternalFuncCall (where OutputIdx may be non-zero).
			{
				const int32 FoldInputIdx = TryIdentityFoldInputIdx(Node);
				if (FoldInputIdx >= 0 && Node->Inputs.IsValidIndex(FoldInputIdx))
				{
					FIrEdge* FoldEdge = Node->Inputs[FoldInputIdx];
					if (FoldEdge && FoldEdge->Producer)
					{
						Module.ReplaceAllUsesWith(Node, FoldEdge->Producer, FoldEdge->OutputIdx);
					}
					bChanged = true;
					continue;
				}
			}

			// 3. Operator lowering (may change Node->Op in-place, or return a new node).
			{
				FIrNode* Lowered = TryLower(Module, Node);
				if (Lowered)
				{
					// Insert new node just before Node in the block, then replace.
					InsertIntoBlock(Lowered, Block, Node->BlockPos);
					Module.ReplaceAllUsesWith(Node, Lowered);
					bChanged = true;
					continue;
				}
			}

			// 4. Fusion rewrites - structural checks on input patterns.
			{
				FIrNode* Fused = TryFuseMulAdd(Module, Node);
				if (!Fused)
				{
					Fused = TryFuseFmaToLerp(Module, Node);
				}
				if (Fused)
				{
					InsertIntoBlock(Fused, Block, Node->BlockPos);
					Module.ReplaceAllUsesWith(Node, Fused);
					bChanged = true;
					continue;
				}
			}

			// 5. Push constant add into Fma chain to expose fusable FMul addends. FAdd(Fma(a,b,FMul(c,d)), K) ->
			//    Fma(a,b, FAdd(FMul(c,d),K)) The resulting FAdd(FMul,K) is fused by step 4 in the next iteration.
			{
				FIrNode* Fused = TryPushAddIntoFmaChain(Module, Node, Block);
				if (Fused)
				{
					// NewAdd was already inserted by TryPushAddIntoFmaChain; Node->BlockPos shifted by 1, so insert
					// NewFma there.
					InsertIntoBlock(Fused, Block, Node->BlockPos);
					Module.ReplaceAllUsesWith(Node, Fused);
					bChanged = true;
					continue;
				}
			}
		}
	}
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

void VectorVMIRRunPasses(FIrModule& Module)
{
	if (!Module.EntryFunction)
	{
		return;
	}

	RemoveStatScopes(Module);
	for (FIrBlock* Block : Module.EntryFunction->Blocks)
	{
		if (Block)
		{
			RunPassesOnBlock(Module, Block);
		}
	}
	Module.CurrentStatScopeIdx = INDEX_NONE;

	// Explicit dead-node sweep: remove pure nodes whose CachedUseCount is zero after all passes have run. Cascade DCE
	// (triggered by ReplaceAllUsesWith) handles nodes that become dead during folding, but ExternalFuncCall nodes whose
	// outputs are never loaded start dead and are never touched by the cascade. A single forward sweep over a snapshot
	// is sufficient: once a dead node is disconnected its input producers may also become dead, and DisconnectRecursive
	// handles the cascade from there.
	for (FIrBlock* Block : Module.EntryFunction->Blocks)
	{
		if (!Block)
		{
			continue;
		}
		TArray<FIrNode*> Snapshot(Block->Nodes);
		for (FIrNode* Node : Snapshot)
		{
			if (Node->Block != nullptr && Node->IsDead())
			{
				Module.DisconnectRecursive(Node);
			}
		}
	}
}
