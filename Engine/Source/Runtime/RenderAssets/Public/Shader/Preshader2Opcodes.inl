// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Unary ops with integer support -- each has 3 opcode variants, with Cast having 3 extra custom "Reuse" opcode variants for different destination types.
// The three extra opcodes conveniently maintain the 3-element stride for surrounding standard unary opcode variants.
PRESHADER2_UNARY_OP(Abs, true)
PRESHADER2_UNARY_OP(Cast, true)
PRESHADER2_UNARY_OP_CAST_REUSE(Cast_ReuseDouble)
PRESHADER2_UNARY_OP_CAST_REUSE(Cast_ReuseInteger)
PRESHADER2_UNARY_OP_CAST_REUSE_LAST(Cast_ReuseLWC)
PRESHADER2_UNARY_OP(Negate, true)
PRESHADER2_UNARY_OP(Saturate, true)
PRESHADER2_UNARY_OP(Sign, true)

// Unary ops without integer support
PRESHADER2_UNARY_OP(ACos, false)
PRESHADER2_UNARY_OP(ASin, false)
PRESHADER2_UNARY_OP(ATan, false)
PRESHADER2_UNARY_OP(Ceil, false)
PRESHADER2_UNARY_OP(Cos, false)
PRESHADER2_UNARY_OP(Exponential, false)
PRESHADER2_UNARY_OP(Exponential2, false)
PRESHADER2_UNARY_OP(Floor, false)
PRESHADER2_UNARY_OP(Frac, false)
PRESHADER2_UNARY_OP(Fractional, false)
PRESHADER2_UNARY_OP(Logarithm, false)
PRESHADER2_UNARY_OP(Logarithm10, false)
PRESHADER2_UNARY_OP(Logarithm2, false)
PRESHADER2_UNARY_OP(Normalize, false)
PRESHADER2_UNARY_OP(Reciprocal, false)
PRESHADER2_UNARY_OP(Round, false)
PRESHADER2_UNARY_OP(Sin, false)
PRESHADER2_UNARY_OP(Sqrt, false)
PRESHADER2_UNARY_OP(Tan, false)
PRESHADER2_UNARY_OP(Truncate, false)

// Non-standard unary ops -- single opcode variant
PRESHADER2_UNARY_OP_CUSTOM(Length)

// Commutative binary ops with integer support -- 7 opcode variants
PRESHADER2_BINARY_OP(Add, true)
PRESHADER2_BINARY_OP(Max, true)
PRESHADER2_BINARY_OP(Min, true)
PRESHADER2_BINARY_OP(Multiply, true)

// Non-commutative binary ops with integer support -- 9 opcode variants
PRESHADER2_BINARY_OP_NONCOMM(Divide, true)
PRESHADER2_BINARY_OP_NONCOMM(Fmod, true)
PRESHADER2_BINARY_OP_NONCOMM(Subtract, true)

// Non-commutative Binary ops without integer support -- 9 opcode variants
PRESHADER2_BINARY_OP_NONCOMM(ATan2, false)

// Non-standard binary ops -- single opcode variant
PRESHADER2_BINARY_OP_CUSTOM(Cross)
PRESHADER2_BINARY_OP_CUSTOM(Dot)

// Ops that don't fall under unary or binary categories
PRESHADER2_OP(Move)				// Opcode(1), MoveCount+Type+FirstMoveSize+SecondMoveSize(1), ResultOffset+ThirdMoveSize(2), SourceOffset(2*N)
PRESHADER2_OP(MoveForFixup)		// Opcode(1), MoveCount+Type(1), ResultOffset(2), ComponentStart(1), SourceRegister(2*N), SourceComponent(1*N)
PRESHADER2_OP(Constant)			// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)

// Predicate ops.  Bool temporaries are integer 0 or 1, one word per component.  Logical, comparison and select ops each have three opcode
// variants:  normal, in place (first value input == output), and reuse (first value input == output == last output).  Constant operands
// are loaded with the Constant op rather than inlined.  New opcodes go at the end, so opcode values in existing bytecode stay valid.
PRESHADER2_LOGICAL_UNARY_OP(Not)
PRESHADER2_LOGICAL_BINARY_OP(And)
PRESHADER2_LOGICAL_BINARY_OP(Or)

// Comparisons of float, double, or integer inputs, always producing integer 0 or 1.  Greater than comparisons are emitted as less than
// comparisons with swapped arguments.
PRESHADER2_COMPARE_OP(LessThan)
PRESHADER2_COMPARE_OP(LessThanOrEqual)
PRESHADER2_COMPARE_OP(Equal)
PRESHADER2_COMPARE_OP(NotEqual)

// Result = Condition != 0 ? A : B, per component.
PRESHADER2_SELECT_OP(Select)

// Conversions between packed bool bits (uniform parameters and GPU visible outputs) and predicates.
PRESHADER2_OP(UnpackBool)		// Opcode(1), ResultOffset(2), PackedBitOffset(2), Dimension(1)
PRESHADER2_OP(PackBool)			// Opcode(1), PackedBitOffset(2), SourceOffset(2), Dimension(1)

// NOTE:  Clamp op is not implemented, caller should generate Min+Max.  Challenge of implementing Clamp as a single op is that there are many
// permutations of register and constant input arguments that need to be dealt with, so it's easier to split in two.  It should be plenty
// efficient with reuse of previous op's result, taking only one extra byte in storage, and one extra op.  Clamp is 0.01% of ops.

// Variants of Reciprocal, Divide and Fmod that leave near-zero float divisors unclamped.  Integer zero divisors are still replaced by 1.
PRESHADER2_UNARY_OP(ReciprocalUnclamped, false)
PRESHADER2_BINARY_OP_NONCOMM(DivideUnclamped, true)
PRESHADER2_BINARY_OP_NONCOMM(FmodUnclamped, true)
