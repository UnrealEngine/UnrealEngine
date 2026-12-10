// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "SpirvCommon.h"

THIRD_PARTY_INCLUDES_START
#include "spirv/unified1/GLSL.std.450.h"
THIRD_PARTY_INCLUDES_END

#include <initializer_list>

namespace UE::VectorVM::Spirv
{

/**
 * Rewrites scalar SPIR-V instructions that VectorVM has no native op for into equivalent sequences of scalar
 * instructions that the SPIR-V to IR front end (FSpirvToIrTranslator) already handles. Run it after ScalarizePrePass;
 * vector-result instructions are left untouched, and the front end rejects any that survive rather than mis-compiling
 * them.
 * The last instruction of each sequence keeps the original ResultId so consumers are unaffected, and new constants are
 * registered directly in the translator's Constants map.
 *
 *   OpSRem                         a - b * (a / b)
 *   OpSMod                         SRem(a, b) + (b if that is nonzero with a sign unlike b's)  sign of b, no overflow
 *   OpShiftRightLogical            (a >> s) & ~((-1 << (31 - s)) << 1)  bit_rshift is arithmetic; the mask clears the sign fill
 *   OpU{Less,Greater}Than[Equal]   signed compare of (a ^ 0x80000000) and (b ^ 0x80000000)
 *   GLSLstd450SmoothStep           t = clamp((x - e0) / (e1 - e0), 0, 1); t * t * (3 - 2 * t), scaled so that ranges
 *                                  at or below the VM's 1e-8 divide guard still divide
 *
 * NOTE: this is a deliberate behavior difference from HLSLcc (VVM_1_0), which rejects every one of these. Its front end
 * refuses integer % ("Integer modulo/remainder is not an allowed operation on ES 2"), and its VectorVM backend has no
 * VMExpressionMap entry for smoothstep or any uint arithmetic/compare/shift (see ir_vm_gen_bytecode_visitor.cpp),
 * failing with "VM does not have a valid operation for ...". VVM_DXC compiles them correctly instead, so a Custom HLSL
 * node that fails under VVM_1_0 can compile and run under VVM_DXC.
 *
 * Unsigned divide, remainder, min/max/clamp and uint <-> float conversions are not lowered: VectorVM has only signed
 * divi/mini/maxi/f2i/i2f, so the front end rejects them, as HLSLcc does.
 */
template <typename InstrType, typename TypeInfoType, typename ConstInfoType>
void LowerUnsupportedScalarOps(
	TArray<InstrType>& Instrs,
	int32& InOutFirstInstrIdx,
	int32& InOutLastInstrIdx,
	uint32 GlslExtSetId,
	const TMap<uint32, TypeInfoType>& Types,
	TMap<uint32, ConstInfoType>& Constants,
	uint32 SpirvIdBound)
{
	if (InOutFirstInstrIdx == INDEX_NONE || InOutLastInstrIdx == INDEX_NONE)
	{
		return;
	}

	auto IsLoweredOp = [GlslExtSetId, &Types](const InstrType& Instr) -> bool
	{
		const TypeInfoType* ResultType = Types.Find(Instr.TypeId);
		if (ResultType == nullptr || ResultType->VecCount > 1)
		{
			return false;
		}

		switch (Instr.Op)
		{
		case SpvOpSRem:
		case SpvOpSMod:
		case SpvOpShiftRightLogical:
		case SpvOpULessThan:
		case SpvOpULessThanEqual:
		case SpvOpUGreaterThan:
		case SpvOpUGreaterThanEqual:
			return Instr.Operands.Num() >= 2;
		case SpvOpExtInst:
			return GlslExtSetId != 0
				&& Instr.Operands.Num() >= 5
				&& Instr.Operands[0] == GlslExtSetId
				&& Instr.Operands[1] == GLSLstd450SmoothStep;
		default:
			return false;
		}
	};

	if (!MakeArrayView(Instrs).Slice(InOutFirstInstrIdx, InOutLastInstrIdx - InOutFirstInstrIdx + 1).ContainsByPredicate(IsLoweredOp))
	{
		return;
	}

	// Global declarations (constants, types, variables) are no longer in Instrs, so the header bound covers them;
	// synthetic IDs from earlier pre-passes sit above that bound, and lowering-created constants are only in
	// Constants, so allocate past all three.
	uint32 NextId = FMath::Max(SpirvIdBound, 1u);
	for (const TPair<uint32, ConstInfoType>& Constant : Constants)
	{
		NextId = FMath::Max(NextId, Constant.Key + 1);
	}
	TMap<uint32, uint32> SpvIdToTypeId;
	SpvIdToTypeId.Reserve(Instrs.Num());
	for (const InstrType& Instr : Instrs)
	{
		if (Instr.ResultId != 0)
		{
			NextId = FMath::Max(NextId, Instr.ResultId + 1);
			if (Instr.TypeId != 0)
			{
				SpvIdToTypeId.Add(Instr.ResultId, Instr.TypeId);
			}
		}
	}

	// Global declarations (OpConstant etc.) are no longer in Instrs at this point, so constants are typed from
	// Constants.
	auto GetOperandTypeId = [&SpvIdToTypeId, &Constants](uint32 SpvId) -> uint32
	{
		if (const uint32* TypeId = SpvIdToTypeId.Find(SpvId))
		{
			return *TypeId;
		}
		if (const ConstInfoType* Constant = Constants.Find(SpvId))
		{
			return Constant->TypeId;
		}
		return 0;
	};

	TMap<uint64, uint32> ConstantCache;
	auto GetConstant = [&ConstantCache, &Constants, &NextId](uint32 TypeId, uint32 RawValue) -> uint32
	{
		const uint64 Key = ((uint64)TypeId << 32) | RawValue;
		if (const uint32* Existing = ConstantCache.Find(Key))
		{
			return *Existing;
		}
		const uint32 ConstantId = NextId++;
		ConstInfoType& Info = Constants.Add(ConstantId);
		Info.TypeId = TypeId;
		Info.RawValue = RawValue;
		ConstantCache.Add(Key, ConstantId);
		return ConstantId;
	};

	auto GetFloatConstant = [&GetConstant](uint32 TypeId, float Value) -> uint32
	{
		uint32 RawValue = 0;
		FMemory::Memcpy(&RawValue, &Value, sizeof(RawValue));
		return GetConstant(TypeId, RawValue);
	};

	TArray<InstrType> NewInstrs;
	NewInstrs.Reserve(Instrs.Num() + 64);
	uint32 SourceWordOffset = 0;

	auto Emit = [&NewInstrs, &NextId, &SourceWordOffset](SpvOp Op, uint32 TypeId, std::initializer_list<uint32> Operands, uint32 ResultId = 0) -> uint32
	{
		if (ResultId == 0)
		{
			ResultId = NextId++;
		}
		InstrType& NewInstr = NewInstrs.AddDefaulted_GetRef();
		NewInstr.Op = Op;
		NewInstr.TypeId = TypeId;
		NewInstr.ResultId = ResultId;
		NewInstr.Operands = TArray<uint32>(Operands);
		NewInstr.WordOffset = SourceWordOffset;
		return ResultId;
	};

	// a - b * (a / b): SPIR-V SRem semantics, since divi truncates toward zero.
	auto EmitRemainder = [&Emit](uint32 TypeId, uint32 A, uint32 B, uint32 ResultId = 0) -> uint32
	{
		const uint32 Quotient = Emit(SpvOpSDiv, TypeId, { A, B });
		const uint32 Product = Emit(SpvOpIMul, TypeId, { B, Quotient });
		return Emit(SpvOpISub, TypeId, { A, Product }, ResultId);
	};

	for (int32 InstrIdx = 0; InstrIdx < InOutFirstInstrIdx; ++InstrIdx)
	{
		NewInstrs.Add(Instrs[InstrIdx]);
	}
	const int32 NewFirstInstrIdx = NewInstrs.Num();

	for (int32 InstrIdx = InOutFirstInstrIdx; InstrIdx <= InOutLastInstrIdx; ++InstrIdx)
	{
		const InstrType& Instr = Instrs[InstrIdx];
		if (!IsLoweredOp(Instr))
		{
			NewInstrs.Add(Instr);
			continue;
		}

		SourceWordOffset = Instr.WordOffset;
		const uint32 TypeId = Instr.TypeId;
		const uint32 ResultId = Instr.ResultId;

		switch (Instr.Op)
		{
		case SpvOpSRem:
		{
			EmitRemainder(TypeId, Instr.Operands[0], Instr.Operands[1], ResultId);
			break;
		}
		case SpvOpSMod:
		{
			// r = SRem(a, b), plus b when r is nonzero and its sign differs from b's. Adding b only in that case keeps the
			// sum in range: r and b have opposite signs, so r + b cannot overflow (SRem(r + b, b) would for
			// SMod(2147483646, 2147483647)). Branch-free with arithmetic shifts (bit_rshift is arithmetic):
			//   SignsDiffer = (r ^ b) >> 31   all ones when the signs differ
			//   NonZero     = (r | -r) >> 31  all ones when r != 0
			const uint32 Divisor = Instr.Operands[1];
			const uint32 Shift31 = GetConstant(TypeId, 31u);
			const uint32 Truncated = EmitRemainder(TypeId, Instr.Operands[0], Divisor);
			const uint32 SignBits = Emit(SpvOpBitwiseXor, TypeId, { Truncated, Divisor });
			const uint32 SignsDiffer = Emit(SpvOpShiftRightArithmetic, TypeId, { SignBits, Shift31 });
			const uint32 Negated = Emit(SpvOpSNegate, TypeId, { Truncated });
			const uint32 NonZeroBits = Emit(SpvOpBitwiseOr, TypeId, { Truncated, Negated });
			const uint32 NonZero = Emit(SpvOpShiftRightArithmetic, TypeId, { NonZeroBits, Shift31 });
			const uint32 AdjustMask = Emit(SpvOpBitwiseAnd, TypeId, { SignsDiffer, NonZero });
			const uint32 Adjust = Emit(SpvOpBitwiseAnd, TypeId, { Divisor, AdjustMask });
			Emit(SpvOpIAdd, TypeId, { Truncated, Adjust }, ResultId);
			break;
		}
		case SpvOpShiftRightLogical:
		{
			// VVM bit_rshift is an arithmetic shift (VVMIntRShift), so clear the bits it copies from the sign bit.
			// Shifting -1 left by (31 - s) and then by 1 avoids an out-of-range shift by 32 when s == 0.
			const uint32 Shift = Instr.Operands[1];
			const uint32 ShiftTypeId = GetOperandTypeId(Shift) != 0 ? GetOperandTypeId(Shift) : TypeId;
			const uint32 Arithmetic = Emit(SpvOpShiftRightArithmetic, TypeId, { Instr.Operands[0], Shift });
			if (const ConstInfoType* ConstantShift = Constants.Find(Shift))
			{
				const uint32 ShiftAmount = ConstantShift->RawValue & 31u;
				Emit(SpvOpBitwiseAnd, TypeId, { Arithmetic, GetConstant(TypeId, 0xFFFFFFFFu >> ShiftAmount) }, ResultId);
				break;
			}
			const uint32 InverseShift = Emit(SpvOpISub, ShiftTypeId, { GetConstant(ShiftTypeId, 31u), Shift });
			const uint32 HighBits = Emit(SpvOpShiftLeftLogical, TypeId, { GetConstant(TypeId, 0xFFFFFFFFu), InverseShift });
			const uint32 SignFill = Emit(SpvOpShiftLeftLogical, TypeId, { HighBits, GetConstant(ShiftTypeId, 1u) });
			const uint32 Mask = Emit(SpvOpNot, TypeId, { SignFill });
			Emit(SpvOpBitwiseAnd, TypeId, { Arithmetic, Mask }, ResultId);
			break;
		}
		case SpvOpULessThan:
		case SpvOpULessThanEqual:
		case SpvOpUGreaterThan:
		case SpvOpUGreaterThanEqual:
		{
			// Flipping the sign bit maps unsigned order onto signed order.
			uint32 OperandTypeId = GetOperandTypeId(Instr.Operands[0]);
			if (OperandTypeId == 0)
			{
				OperandTypeId = GetOperandTypeId(Instr.Operands[1]);
			}
			if (OperandTypeId == 0)
			{
				NewInstrs.Add(Instr);
				break;
			}
			const uint32 SignBit = GetConstant(OperandTypeId, 0x80000000u);
			const uint32 BiasedA = Emit(SpvOpBitwiseXor, OperandTypeId, { Instr.Operands[0], SignBit });
			const uint32 BiasedB = Emit(SpvOpBitwiseXor, OperandTypeId, { Instr.Operands[1], SignBit });
			const SpvOp SignedOp = Instr.Op == SpvOpULessThan        ? SpvOpSLessThan
			                     : Instr.Op == SpvOpULessThanEqual   ? SpvOpSLessThanEqual
			                     : Instr.Op == SpvOpUGreaterThan     ? SpvOpSGreaterThan
			                                                          : SpvOpSGreaterThanEqual;
			Emit(SignedOp, TypeId, { BiasedA, BiasedB }, ResultId);
			break;
		}
		case SpvOpExtInst:
		{
			const uint32 Edge0 = Instr.Operands[2];
			const uint32 Edge1 = Instr.Operands[3];
			const uint32 X = Instr.Operands[4];
			// t = clamp((x - e0) / (e1 - e0), 0, 1) without losing small ranges to the VM's guarded divide, which returns 0
			// when |divisor| <= 1e-8:
			//   Clamped = clamp(x - e0, min(0, Range), max(0, Range))  same t, and |Clamped| <= |Range|
			//   Small   = clamp((2e-8 - |Range|) * 1e30, 0, 1)         1 when |Range| < 2e-8, else 0. The difference is
			//                                                          exact, and its smallest nonzero value times 1e30
			//                                                          is far above 1.
			//   Scale   = Small * 2^126 + 1                            2^126 or 1: 2^126 lifts every nonzero float range
			//                                                          (denormals included) above the guard, and
			//                                                          |Range| < 2e-8 keeps the products finite.
			//   t       = clamp((Clamped * Scale) / (Range * Scale), 0, 1)
			// A zero range gives t = 0.
			const uint32 Zero = GetFloatConstant(TypeId, 0.0f);
			const uint32 One = GetFloatConstant(TypeId, 1.0f);
			auto EmitGlsl = [&Emit, GlslExtSetId, TypeId](GLSLstd450 Op, uint32 A, uint32 B = 0, uint32 C = 0) -> uint32
			{
				if (C != 0)
				{
					return Emit(SpvOpExtInst, TypeId, { GlslExtSetId, static_cast<uint32>(Op), A, B, C });
				}
				if (B != 0)
				{
					return Emit(SpvOpExtInst, TypeId, { GlslExtSetId, static_cast<uint32>(Op), A, B });
				}
				return Emit(SpvOpExtInst, TypeId, { GlslExtSetId, static_cast<uint32>(Op), A });
			};
			const uint32 Range = Emit(SpvOpFSub, TypeId, { Edge1, Edge0 });
			const uint32 Offset = Emit(SpvOpFSub, TypeId, { X, Edge0 });
			const uint32 Lo = EmitGlsl(GLSLstd450FMin, Zero, Range);
			const uint32 Hi = EmitGlsl(GLSLstd450FMax, Zero, Range);
			const uint32 Clamped = EmitGlsl(GLSLstd450FClamp, Offset, Lo, Hi);
			const uint32 AbsRange = EmitGlsl(GLSLstd450FAbs, Range);
			const uint32 Margin = Emit(SpvOpFSub, TypeId, { GetFloatConstant(TypeId, 2.e-8f), AbsRange });
			const uint32 MarginScaled = Emit(SpvOpFMul, TypeId, { Margin, GetFloatConstant(TypeId, 1.e30f) });
			const uint32 Small = EmitGlsl(GLSLstd450FClamp, MarginScaled, Zero, One);
			const uint32 Scale = EmitGlsl(GLSLstd450Fma, Small, GetConstant(TypeId, 0x7E800000u), One); // 2^126
			const uint32 ScaledOffset = Emit(SpvOpFMul, TypeId, { Clamped, Scale });
			const uint32 ScaledRange = Emit(SpvOpFMul, TypeId, { Range, Scale });
			const uint32 Ratio = Emit(SpvOpFDiv, TypeId, { ScaledOffset, ScaledRange });
			const uint32 T = EmitGlsl(GLSLstd450FClamp, Ratio, Zero, One);
			const uint32 TSquared = Emit(SpvOpFMul, TypeId, { T, T });
			const uint32 TwoT = Emit(SpvOpFMul, TypeId, { GetFloatConstant(TypeId, 2.0f), T });
			const uint32 Cubic = Emit(SpvOpFSub, TypeId, { GetFloatConstant(TypeId, 3.0f), TwoT });
			Emit(SpvOpFMul, TypeId, { TSquared, Cubic }, ResultId);
			break;
		}
		default:
		{
			NewInstrs.Add(Instr);
			break;
		}
		}
	}

	const int32 NewLastInstrIdx = NewInstrs.Num() - 1;
	for (int32 InstrIdx = InOutLastInstrIdx + 1; InstrIdx < Instrs.Num(); ++InstrIdx)
	{
		NewInstrs.Add(Instrs[InstrIdx]);
	}

	Instrs = MoveTemp(NewInstrs);
	InOutFirstInstrIdx = NewFirstInstrIdx;
	InOutLastInstrIdx = NewLastInstrIdx;
}

} // namespace UE::VectorVM::Spirv
