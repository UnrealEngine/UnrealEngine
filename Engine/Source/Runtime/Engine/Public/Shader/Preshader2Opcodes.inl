// Copyright Epic Games, Inc. All Rights Reserved.

//-V501
//-V521

// Unary ops with integer support -- each has 3 opcode variants, with Cast having 3 extra custom "Reuse" opcode variants for different destination types.
// The three extra opcodes conveniently maintain the 3-element stride for surrounding standard unary opcode variants.
PRESHADER2_UNARY_OP(Abs)
PRESHADER2_UNARY_OP(Cast)
PRESHADER2_UNARY_OP_CAST_REUSE(Cast_ReuseDouble)
PRESHADER2_UNARY_OP_CAST_REUSE(Cast_ReuseInteger)
PRESHADER2_UNARY_OP_CAST_REUSE(Cast_ReuseLWC)
PRESHADER2_UNARY_OP(Negate)
PRESHADER2_UNARY_OP(Saturate)
PRESHADER2_UNARY_OP(Sign)

// Unary ops without integer support
PRESHADER2_UNARY_OP(ACos)
PRESHADER2_UNARY_OP(ASin)
PRESHADER2_UNARY_OP(ATan)
PRESHADER2_UNARY_OP(Ceil)
PRESHADER2_UNARY_OP(Cos)
PRESHADER2_UNARY_OP(Exponential)
PRESHADER2_UNARY_OP(Exponential2)
PRESHADER2_UNARY_OP(Floor)
PRESHADER2_UNARY_OP(Frac)
PRESHADER2_UNARY_OP(Fractional)
PRESHADER2_UNARY_OP(Logarithm)
PRESHADER2_UNARY_OP(Logarithm10)
PRESHADER2_UNARY_OP(Logarithm2)
PRESHADER2_UNARY_OP(Normalize)
PRESHADER2_UNARY_OP(Reciprocal)
PRESHADER2_UNARY_OP(Round)
PRESHADER2_UNARY_OP(Sin)
PRESHADER2_UNARY_OP(Sqrt)
PRESHADER2_UNARY_OP(Tan)
PRESHADER2_UNARY_OP(Truncate)

// Non-standard unary ops -- single opcode variant
PRESHADER2_UNARY_OP_CUSTOM(Length)

// Binary ops with integer support -- each has 7 opcode variants
PRESHADER2_BINARY_OP(Add)
PRESHADER2_BINARY_OP(Divide)
PRESHADER2_BINARY_OP(Fmod)
PRESHADER2_BINARY_OP(Max)
PRESHADER2_BINARY_OP(Min)
PRESHADER2_BINARY_OP(Multiply)
PRESHADER2_BINARY_OP(Subtract)

// Binary ops without integer support
PRESHADER2_BINARY_OP(ATan2)

// Non-standard binary ops -- single opcode variant
PRESHADER2_BINARY_OP_CUSTOM(Cross)
PRESHADER2_BINARY_OP_CUSTOM(Dot)

// Ops that don't fall under unary or binary categories
PRESHADER2_OP(Move)			// Opcode(1), MoveCount+Type+FirstMoveSize+SecondMoveSize(1), ResultOffset+ThirdMoveSize(2), SourceOffset(2*N)
PRESHADER2_OP(Constant)		// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)

// Texture inputs
PRESHADER2_OP(RuntimeVirtualTextureUniform)
PRESHADER2_OP(TexelSize)
PRESHADER2_OP(TextureSize)

// External inputs (TODO:  Unimplemented)
PRESHADER2_OP(ExternalTextureCoordinateScaleRotation)
PRESHADER2_OP(ExternalTextureCoordinateOffset)
PRESHADER2_OP(SparseVolumeTextureUniform)

// NOTE:  Clamp op is not implemented, caller should generate Min+Max.  Challenge of implementing Clamp as a single op is that there are many
// permutations of register and constant input arguments that need to be dealt with, so it's easier to split in two.  It should be plenty
// efficient with reuse of previous op's result, taking only one extra byte in storage, and one extra op.  Clamp is 0.01% of ops.
