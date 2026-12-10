// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Preshader2.h: New Preshader interface.
=============================================================================*/

#pragma once

#include "Shader/Preshader.h"
#include "UObject/NameTypes.h"

#define UE_API RENDERASSETS_API

#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER)		\
	OP_NAME,											\
	OP_NAME ## _InPlace,								\
	OP_NAME ## _Reuse,

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)	\
	OP_NAME,											\
	OP_NAME ## _InPlace,								\
	OP_NAME ## _Reuse,									\
	OP_NAME ## _Const,									\
	OP_NAME ## _ConstInPlace,							\
	OP_NAME ## _ConstReuse,								\
	OP_NAME ## _ConstReuseScalar,

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER)	\
	OP_NAME,													\
	OP_NAME ## _InPlace,										\
	OP_NAME ## _Reuse,											\
	OP_NAME ## _Const,											\
	OP_NAME ## _ConstInPlace,									\
	OP_NAME ## _ConstReuse,										\
	OP_NAME ## _ConstReuseScalar,								\
	OP_NAME ## _ConstSwapReuse,									\
	OP_NAME ## _ConstSwapReuseScalar,

#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) OP_NAME,
#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) OP_NAME,
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) OP_NAME,
#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) OP_NAME,
#define PRESHADER2_OP(OP_NAME) OP_NAME,

#define PRESHADER2_PREDICATE_OP(OP_NAME)	\
	OP_NAME,								\
	OP_NAME ## _InPlace,					\
	OP_NAME ## _Reuse,

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_COMPARE_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_SELECT_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)

enum class EPreshader2Opcode : uint8
{
	Invalid,

	#include "Preshader2Opcodes.inl"

	// Standard unary ops have three variations:  normal, in place (input == output), and reuse (input == output == last output)
	UnaryFirst = Abs,
	UnaryNoInt = ACos,			// First unary op that doesn't support integer types
	UnaryCustom = Length,		// First custom unary op with a single opcode variant instead of 3
	UnaryLast = Length,

	// Commutative binary ops have seven variations:  normal, in place (first input == output), reuse (first input == output == last output),
	// plus four variations with inline constant second arguments (normal, in place, reuse, reuse with scalar constant).
	BinaryFirst = Add,

	// Non-commutative binary ops add two variatons to the above (swap reuse, swap reuse with scalar constant), where the order of
	// arguments is implicitly swapped (constant is first).
	BinaryNonCommutative = Divide,

	BinaryNoInt = ATan2,		// First binary op that doesn't support integer types
	BinaryCustom = Cross,		// First binary op with a single opcode variant, instead of 7 or 9
	BinaryLast = Dot,

	// Logical ops on integer 0 / 1 predicates, three variations each:  normal, in place, and reuse.
	LogicalFirst = Not,
	LogicalLast = Or,

	// Comparisons, three variations each.  Inputs may be float, double, or integer, the result is always an integer predicate.
	CompareFirst = LessThan,
	CompareLast = NotEqual,

	// Unclamped division variants, appended after the other ops so existing opcode values stay valid.  Same variations as their groups.
	UnaryUnclamped = ReciprocalUnclamped,	// Unary, no integer support
	BinaryUnclampedFirst = DivideUnclamped,	// Non-commutative binary, integer support
	BinaryUnclampedLast = FmodUnclamped,
};

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_BINARY_OP_NONCOMM
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_PREDICATE_OP
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP

enum class EPreshader2Type : uint8
{
	Float,
	Double,
	Integer,
	LWC				// Large World Coordinates.  Not supported by math ops, only as an output format for the Cast op.
};

namespace UE::Preshader2
{

// Evaluate opcodes.
UE_API void Evaluate(UE::Shader::FPreshaderDataContext& DataContext);

}  // namespace UE::Preshader2

#undef UE_API