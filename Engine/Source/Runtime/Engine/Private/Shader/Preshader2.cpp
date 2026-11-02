// Copyright Epic Games, Inc. All Rights Reserved.

#include "Shader/Preshader2.h"
#include "Shader/PreshaderEvaluate.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialUniformExpressions.h"
#include "Math/DoubleFloat.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::Preshader2
{

#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),									\
	TEXT(#OP_NAME "_InPlace"),						\
	TEXT(#OP_NAME "_Reuse"),

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),										\
	TEXT(#OP_NAME "_InPlace"),							\
	TEXT(#OP_NAME "_Reuse"),							\
	TEXT(#OP_NAME "_Const"),							\
	TEXT(#OP_NAME "_ConstInPlace"),						\
	TEXT(#OP_NAME "_ConstReuse"),						\
	TEXT(#OP_NAME "_ConstReuseScalar"),

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),												\
	TEXT(#OP_NAME "_InPlace"),									\
	TEXT(#OP_NAME "_Reuse"),									\
	TEXT(#OP_NAME "_Const"),									\
	TEXT(#OP_NAME "_ConstInPlace"),								\
	TEXT(#OP_NAME "_ConstReuse"),								\
	TEXT(#OP_NAME "_ConstReuseScalar"),							\
	TEXT(#OP_NAME "_ConstSwapReuse"),							\
	TEXT(#OP_NAME "_ConstSwapReuseScalar"),

#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_OP(OP_NAME) TEXT(#OP_NAME),

#define PRESHADER2_PREDICATE_OP(OP_NAME)	\
	TEXT(#OP_NAME),							\
	TEXT(#OP_NAME "_InPlace"),				\
	TEXT(#OP_NAME "_Reuse"),

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_COMPARE_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_SELECT_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)

static const TCHAR* GPreshader2OpcodeNames[] =
{
	TEXT("Invalid"),
	#include "Shader/Preshader2Opcodes.inl"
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

static const TCHAR* GPreshader2TypeNames[] =
{
	TEXT("float"),		// EPreshader2Type::Float
	TEXT("double"),		// EPreshader2Type::Double
	TEXT("int"),		// EPreshader2Type::Integer,
	TEXT("LWC"),		// EPreshader2Type::LWC
};

static const TCHAR* GPreshader2DimensionNames[] =
{
	TEXT("?"),			// Invalid zero dimension
	TEXT(""),			// Use an empty string for one
	TEXT("2"),
	TEXT("3"),
	TEXT("4"),
	TEXT("5"),			// Fill out the array to avoid static analysis warnings when reading from it,
	TEXT("6"),			// even though valid opcodes won't have dimensions above 4 set.
	TEXT("7"),
};

// Table of swizzles by first component index and component count
static const TCHAR* GPreshader2LinearSwizzles[4][5] =
{
	{ TEXT(".?"), TEXT(".x"), TEXT(".xy"), TEXT(".xyz"), TEXT(".xyzw") },
	{ TEXT(".?"), TEXT(".y"), TEXT(".yz"), TEXT(".yzw"), TEXT(".????") },
	{ TEXT(".?"), TEXT(".z"), TEXT(".zw"), TEXT(".???"), TEXT(".????") },
	{ TEXT(".?"), TEXT(".w"), TEXT(".??"), TEXT(".???"), TEXT(".????") },
};

// Matches GetSafeDivisor in ShaderValue.cpp -- clamps near-zero divisors to avoid inf/NaN.
template<typename T>
FORCENOINLINE static T GetSafeDivisor(T Number)
{
	if (FMath::Abs(Number) < (T)UE_DELTA)
	{
		return (Number < 0) ? -(T)UE_DELTA : (T)UE_DELTA;
	}
	return Number;
}

template<>
FORCENOINLINE int32 GetSafeDivisor<int32>(int32 Number)
{
	return Number != 0 ? Number : 1;
}

struct FOpAbs { template<typename T> static T Call(T Value) { return FMath::Abs(Value); } };
struct FOpACos { template<typename T> static T Call(T Value) { return FMath::Acos(Value); } };
struct FOpASin { template<typename T> static T Call(T Value) { return FMath::Asin(Value); } };
struct FOpATan { template<typename T> static T Call(T Value) { return FMath::Atan(Value); } };
struct FOpCeil { template<typename T> static T Call(T Value) { return FMath::CeilToFloat(Value); } };
struct FOpCos { template<typename T> static T Call(T Value) { return FMath::Cos(Value); } };
struct FOpExponential { template<typename T> static T Call(T Value) { return FMath::Exp(Value); } };
struct FOpExponential2 { template<typename T> static T Call(T Value) { return FMath::Exp2(Value); } };
struct FOpFloor { template<typename T> static T Call(T Value) { return FMath::FloorToFloat(Value); } };
struct FOpFrac { template<typename T> static T Call(T Value) { return FMath::Frac(Value); } };
struct FOpFractional { template<typename T> static T Call(T Value) { return FMath::Fractional(Value); } };
struct FOpLogarithm { template<typename T> static T Call(T Value) { return FMath::Loge(Value); } };
struct FOpLogarithm2 { template<typename T> static T Call(T Value) { return FMath::Log2(Value); } };
struct FOpLogarithm10 { template<typename T> static T Call(T Value)
{
	static const T LogToLog10 = (T)1.0 / FMath::Loge((T)10);
	return FMath::Loge(Value) * LogToLog10;
}};
struct FOpNegate { template<typename T> static T Call(T Value) { return -Value; } };
struct FOpReciprocal { template<typename T> static T Call(T Value) { return (T)1 / GetSafeDivisor(Value); } };
struct FOpRound { template<typename T> static T Call(T Value) { return FMath::RoundToFloat(Value); } };
struct FOpSaturate { template<typename T> static T Call(T Value) { return FMath::Clamp(Value, (T)0, (T)1); } };
struct FOpSign { template<typename T> static T Call(T Value) { return FMath::Sign(Value); } };
struct FOpSin { template<typename T> static T Call(T Value) { return FMath::Sin(Value); } };
struct FOpSqrt { template<typename T> static T Call(T Value) { return FMath::Sqrt(Value); } };
struct FOpTan { template<typename T> static T Call(T Value) { return FMath::Tan(Value); } };
struct FOpTruncate { template<typename T> static T Call(T Value) { return FMath::TruncToFloat(Value); } };

struct FOpAdd { template<typename T> static T Call(T A, T B) { return A + B; } };
struct FOpSubtract { template<typename T> static T Call(T A, T B) { return A - B; } };
struct FOpMultiply { template<typename T> static T Call(T A, T B) { return A * B; } };
struct FOpDivide { template<typename T> static T Call(T A, T B) { return A / GetSafeDivisor(B); } };
struct FOpMin { template<typename T> static T Call(T A, T B) { return FMath::Min(A, B); } };
struct FOpMax { template<typename T> static T Call(T A, T B) { return FMath::Max(A, B); } };
struct FOpATan2 { template<typename T> static T Call(T A, T B) { return FMath::Atan2(A, B); } };

// Note:  we are not defining a separate opcode for Fmod and Modulo.  Operations on integer will do Modulo, while operations on float will do Fmod.
struct FOpFmod
{
	static float Call(float A, float B) { return FMath::Fmod(A, GetSafeDivisor(B)); }
	static double Call(double A, double B) { return FMath::Fmod(A, GetSafeDivisor(B)); }
	static int32 Call(int32 A, int32 B) { return A % GetSafeDivisor(B); }
};

// Logical ops, assuming canonical 0 / 1 predicate inputs.
struct FOpNot { static int32 Call(int32 A) { return A ^ 1; } };
struct FOpAnd { static int32 Call(int32 A, int32 B) { return A & B; } };
struct FOpOr { static int32 Call(int32 A, int32 B) { return A | B; } };

// Comparisons.  bUnorderedResult is the result when either floating point input is NaN.
struct FOpLessThan { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A < B; } };
struct FOpLessThanOrEqual { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A <= B; } };
struct FOpEqual { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A == B; } };
struct FOpNotEqual { static constexpr bool bUnorderedResult = true; template<typename T> static bool Call(T A, T B) { return A != B; } };

// Ops that aren't per-component.  These are dummy structures for template specialization or overloading, and don't need an operator implementation.
// Unary.
struct FOpCast {};
struct FOpLength {};
struct FOpNormalize {};

// Binary.
struct FOpCross {};
struct FOpDot {};

// Custom.
struct FOpConstant {};
struct FOpMove {};
struct FOpMoveForFixup {};

// External Inputs.
struct FOpExternalTextureCoordinateOffset {};
struct FOpExternalTextureCoordinateScaleRotation {};
struct FOpRuntimeVirtualTextureUniform {};
struct FOpSparseVolumeTextureUniform {};
struct FOpTexelSize {};
struct FOpTextureSize {};

// Packed bool conversions.
struct FOpUnpackBool {};
struct FOpPackBool {};

// Forward declarations.
static void AppendOffset(TMemoryImageArray<uint8>& Opcodes, uint16 Offset);
static void EnablePreshader2(UE::Shader::FPreshaderData& PreshaderData);

static float& AsFloat(void* Buffer, int32 Offset, int32 Index)
{
	return ((float*)Buffer)[Offset + Index];
}

static double& AsDouble(void* Buffer, int32 Offset, int32 Index)
{
	// Offset is always in 32-bit words, while Index applies to the double type, so the Index gets doubled.
	return (double&)((int32*)Buffer)[Offset + Index*2];
}

static int32& AsInt(void* Buffer, int32 Offset, int32 Index)
{
	return ((int32*)Buffer)[Offset + Index];
}

static uint16 FetchOffset(const uint8* Ptr)
{
	return (uint16)Ptr[0] | ((uint16)Ptr[1] << 8);
}

// Increments OpcodePtr by the size of T.
template<typename T>
void FetchDataValue(const uint8*& OpcodePtr, T& Value)
{
	FMemory::Memcpy(&Value, OpcodePtr, sizeof(T));
	OpcodePtr += sizeof(T);
}

// Bounds checking utility functions -- we want to bounds check once, rather than per component in vector operations, to reduce overhead in non-shipping builds.
static FORCEINLINE void BoundsCheck(TArrayView<float> Buffer, int32 Offset, int32 Dimension, bool bDouble = false)
{
	if (bDouble)
	{
		Dimension *= 2;
	}
	check(Offset + Dimension <= Buffer.Num());
}

static FORCEINLINE void BoundsCheck(TArrayView<float> Buffer, int32 ResultOffset, int32 AOffset, int32 Dimension, bool bDouble = false)
{
	if (bDouble)
	{
		Dimension *= 2;
	}
	check(FMath::Max(AOffset, ResultOffset) + Dimension <= Buffer.Num());
}

static FORCEINLINE void BoundsCheck(TArrayView<float> Buffer, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 Dimension, bool bAScalar, bool bBScalar, bool bDouble = false)
{
	if (bDouble)
	{
		Dimension *= 2;
	}
	check(FMath::Max3(ResultOffset + Dimension, AOffset + (bAScalar ? 1 : Dimension), BOffset + (bBScalar ? 1 : Dimension)) <= Buffer.Num());
}

// UnaryEvaluate accepts Type as a reference, as the Normalize op changes the type of its output to float.
template<typename TOp, bool bAllowInt>
void UnaryEvaluate(TArrayView<float> Buffer, EPreshader2Type& Type, int32 Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	int32 LocalDimension = Dimension & 0x7;
	float* BufferData = Buffer.GetData();

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension);

		// This binary tree based on the dimension generates more compact code than a "for" loop for float / double types.
		float A = TOp::Call(AsFloat(BufferData, AOffset, 0));
		if (LocalDimension >= 3)
		{
			float B = TOp::Call(AsFloat(BufferData, AOffset, 1));
			float C = TOp::Call(AsFloat(BufferData, AOffset, 2));
			if (LocalDimension == 4)
			{
				AsFloat(BufferData, ResultOffset, 3) = TOp::Call(AsFloat(BufferData, AOffset, 3));
			}
			AsFloat(BufferData, ResultOffset, 1) = B;
			AsFloat(BufferData, ResultOffset, 2) = C;
		}
		else if (LocalDimension == 2)
		{
			AsFloat(BufferData, ResultOffset, 1) = TOp::Call(AsFloat(BufferData, AOffset, 1));
		}
		AsFloat(BufferData, ResultOffset, 0) = A;
	}
	else if (!bAllowInt || Type == EPreshader2Type::Double)
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension, /*bDouble=*/ true);

		double A = TOp::Call(AsDouble(BufferData, AOffset, 0));
		if (LocalDimension >= 3)
		{
			double B = TOp::Call(AsDouble(BufferData, AOffset, 1));
			double C = TOp::Call(AsDouble(BufferData, AOffset, 2));
			if (LocalDimension == 4)
			{
				AsDouble(BufferData, ResultOffset, 3) = TOp::Call(AsDouble(BufferData, AOffset, 3));
			}
			AsDouble(BufferData, ResultOffset, 1) = B;
			AsDouble(BufferData, ResultOffset, 2) = C;
		}
		else if (LocalDimension == 2)
		{
			AsDouble(BufferData, ResultOffset, 1) = TOp::Call(AsDouble(BufferData, AOffset, 1));
		}
		AsDouble(BufferData, ResultOffset, 0) = A;
	}
	else if constexpr (bAllowInt)
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension);

		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			AsInt(BufferData, ResultOffset, Index) = TOp::Call(AsInt(BufferData, AOffset, Index));
		}
	}
}

// Specialization of UnaryEvaluate for Normalize
template <>
void UnaryEvaluate<FOpNormalize, false>(TArrayView<float> Buffer, EPreshader2Type& Type, int32 Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	int32 LocalDimension = Dimension & 0x7;
	float* BufferData = Buffer.GetData();

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension);

		float MagnitudeScale = 0.0f;
		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			MagnitudeScale += FMath::Square(AsFloat(BufferData, AOffset, Index));
		}
		MagnitudeScale = FMath::InvSqrt(FMath::Max(MagnitudeScale, UE_DELTA * UE_DELTA));

		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			AsFloat(BufferData, ResultOffset, Index) = AsFloat(BufferData, AOffset, Index) * MagnitudeScale;
		}
	}
	else
	{
		// Result is float, A is double
		BoundsCheck(Buffer, ResultOffset, LocalDimension);
		BoundsCheck(Buffer, AOffset, LocalDimension, /*bDouble=*/ true);

		// Note that normalize automatically downcasts double inputs to float!
		double MagnitudeScale = 0.0f;
		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			MagnitudeScale += FMath::Square(AsDouble(BufferData, AOffset, Index));
		}
		MagnitudeScale = FMath::InvSqrt(FMath::Max(MagnitudeScale, UE_DOUBLE_DELTA * UE_DOUBLE_DELTA));

		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			AsFloat(BufferData, ResultOffset, Index) = (float)(AsDouble(BufferData, AOffset, Index) * MagnitudeScale);
		}

		// Tell the caller we changed the type
		Type = EPreshader2Type::Float;
	}
}

// Specialization of UnaryEvaluate for Cast.
template <>
void UnaryEvaluate<FOpCast, true>(TArrayView<float> Buffer, EPreshader2Type& Type, int32 Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	int32 LocalDimension = Dimension & 0x7;
	float* BufferData = Buffer.GetData();

	// The cast op includes the source type in the Dimension byte.
	EPreshader2Type DestType = EPreshader2Type((Dimension >> 4) & 0x3);

	if (DestType == EPreshader2Type::Float)
	{
		if (Type == EPreshader2Type::Double)
		{
			// Result is float, A is double
			BoundsCheck(Buffer, ResultOffset, LocalDimension);
			BoundsCheck(Buffer, AOffset, LocalDimension, /*bDouble=*/ true);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				AsFloat(BufferData, ResultOffset, Index) = (float)AsDouble(BufferData, AOffset, Index);
			}
		}
		else
		{
			BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension);

			// EPreshader2Type::Integer
			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				AsFloat(BufferData, ResultOffset, Index) = (float)AsInt(BufferData, AOffset, Index);
			}
		}
	}
	else if (DestType == EPreshader2Type::LWC || DestType == EPreshader2Type::Double)
	{
		// We have to consider the possibility of in-place conversion (writing LWC or Double in place to a location that contains
		// the source data of a smaller type we are reading from), so store values to a temporary array in a first pass.
		double Temp[4];
		if (Type == EPreshader2Type::Float)
		{
			BoundsCheck(Buffer, AOffset, LocalDimension);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				Temp[Index] = AsFloat(BufferData, AOffset, Index);
			}
		}
		else if (Type == EPreshader2Type::Double)
		{
			BoundsCheck(Buffer, AOffset, LocalDimension, /*bDouble=*/ true);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				Temp[Index] = AsDouble(BufferData, AOffset, Index);
			}
		}
		else
		{
			// EPreshader2Type::Integer
			BoundsCheck(Buffer, AOffset, LocalDimension);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				Temp[Index] = AsInt(BufferData, AOffset, Index);
			}
		}

		BoundsCheck(Buffer, ResultOffset, LocalDimension, /*bDouble=*/ true);

		if (DestType == EPreshader2Type::LWC)
		{
			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				FLargeWorldRenderScalar LWCValue(Temp[Index]);
				AsFloat(BufferData, ResultOffset, Index*2 + 0) = LWCValue.GetTile();
				AsFloat(BufferData, ResultOffset, Index*2 + 1) = LWCValue.GetOffset();
			}
		}
		else
		{
			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				AsDouble(BufferData, ResultOffset, Index) = Temp[Index];
			}
		}
	}
	else if (DestType == EPreshader2Type::Integer)
	{
		if (Type == EPreshader2Type::Float)
		{
			BoundsCheck(Buffer, ResultOffset, AOffset, LocalDimension);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				AsInt(BufferData, ResultOffset, Index) = (int32)AsFloat(BufferData, AOffset, Index);
			}
		}
		else
		{
			// EPreshader2Type::Double
			// Result is integer, A is double
			BoundsCheck(Buffer, ResultOffset, LocalDimension);
			BoundsCheck(Buffer, AOffset, LocalDimension, /*bDouble=*/ true);

			for (int32 Index = 0; Index < LocalDimension; ++Index)
			{
				AsInt(BufferData, ResultOffset, Index) = (int32)AsDouble(BufferData, AOffset, Index);
			}
		}
	}

	// Update Type to DestType, as Type is preserved across loop iterations for Reuse opcode variants.
	Type = DestType;
}

// Specialization of UnaryEvaluate for Length.
static void UnaryEvaluate(const FOpLength&, TArrayView<float> Buffer, EPreshader2Type Type, int32& Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	int32 LocalDimension = Dimension & 0x7;
	float* BufferData = Buffer.GetData();

	// Override "Dimension" to 1, indicating output is a scalar!
	Dimension = 1;

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, AOffset, LocalDimension);
		BoundsCheck(Buffer, ResultOffset, 1);

		float MagnitudeScale = 0.0f;
		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			MagnitudeScale += FMath::Square(AsFloat(BufferData, AOffset, Index));
		}
		AsFloat(BufferData, ResultOffset, 0) = FMath::Sqrt(MagnitudeScale);
	}
	else
	{
		BoundsCheck(Buffer, AOffset, LocalDimension, /*bDouble=*/ true);
		BoundsCheck(Buffer, ResultOffset, 1, /*bDouble=*/ true);

		double MagnitudeScale = 0.0f;
		for (int32 Index = 0; Index < LocalDimension; ++Index)
		{
			MagnitudeScale += FMath::Square(AsDouble(BufferData, AOffset, Index));
		}
		AsDouble(BufferData, ResultOffset, 0) = FMath::Sqrt(MagnitudeScale);
	}
}

// Evaluate a standard per component binary op.  AInc and BInc are array increments which allow for either input argument to be a scalar.
// A zero increment will use the same input component for each item.
template<typename TOp, bool bAllowInt>
void BinaryEvaluate(TArrayView<float> Buffer, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, Dimension, AInc == 0, BInc == 0);

		// We do index 0 last, to handle in-place overwriting of result scalar with vector
		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsFloat(BufferData, ResultOffset, Index) = TOp::Call(AsFloat(BufferData, AOffset, AInc*Index), AsFloat(BufferData, BOffset, BInc*Index));
		}
		AsFloat(BufferData, ResultOffset, 0) = TOp::Call(AsFloat(BufferData, AOffset, 0), AsFloat(BufferData, BOffset, 0));
	}
	else if (!bAllowInt || Type == EPreshader2Type::Double)
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, Dimension, AInc == 0, BInc == 0, /*bDouble=*/ true);

		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsDouble(BufferData, ResultOffset, Index) = TOp::Call(AsDouble(BufferData, AOffset, AInc*Index), AsDouble(BufferData, BOffset, BInc*Index));
		}
		AsDouble(BufferData, ResultOffset, 0) = TOp::Call(AsDouble(BufferData, AOffset, 0), AsDouble(BufferData, BOffset, 0));
	}
	else if constexpr (bAllowInt)
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, Dimension, AInc == 0, BInc == 0);

		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsInt(BufferData, ResultOffset, Index) = TOp::Call(AsInt(BufferData, AOffset, AInc*Index), AsInt(BufferData, BOffset, BInc*Index));
		}
		AsInt(BufferData, ResultOffset, 0) = TOp::Call(AsInt(BufferData, AOffset, 0), AsInt(BufferData, BOffset, 0));
	}
}

// Variant of binary evaluate that accepts an immediate constant.
template<typename TOp, bool bAllowInt, bool bAllowSwap>
void BinaryEvaluateConst(TArrayView<float> Buffer, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, const uint8*& BData, int32 AInc, int32 BInc, int32 Swapped)
{
	float* BufferData = Buffer.GetData();

	// Copy data to an aligned buffer
	double BDataCopy[4];
	int32 CopyNum = BInc ? Dimension : 1;
	int32 CopySize = CopyNum * (Type == EPreshader2Type::Double ? 8 : 4);
	FMemory::Memcpy(BDataCopy, BData, CopySize);

	// Increment input pointer by copy size
	BData += CopySize;

	// Bounds check before the optional swap of the arguments
	BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1, Type == EPreshader2Type::Double);
	BoundsCheck(Buffer, ResultOffset, Dimension, Type == EPreshader2Type::Double);

	void* APtr = BufferData + AOffset;
	void* BPtr = BDataCopy;
	if constexpr (bAllowSwap)
	{
		if (Swapped)
		{
			::Swap(APtr, BPtr);
			::Swap(AInc, BInc);
		}
	}

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		// We do index 0 last, to handle in-place overwriting of result scalar with vector
		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsFloat(BufferData, ResultOffset, Index) = TOp::Call(AsFloat(APtr, 0, AInc*Index), AsFloat(BPtr, 0, BInc*Index));
		}
		AsFloat(BufferData, ResultOffset, 0) = TOp::Call(AsFloat(APtr, 0, 0), AsFloat(BPtr, 0, 0));
	}
	else if (!bAllowInt || Type == EPreshader2Type::Double)
	{
		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsDouble(BufferData, ResultOffset, Index) = TOp::Call(AsDouble(APtr, 0, AInc*Index), AsDouble(BPtr, 0, BInc*Index));
		}
		AsDouble(BufferData, ResultOffset, 0) = TOp::Call(AsDouble(APtr, 0, 0), AsDouble(BPtr, 0, 0));
	}
	else if constexpr (bAllowInt)
	{
		for (int32 Index = 1; Index < Dimension; ++Index)
		{
			AsInt(BufferData, ResultOffset, Index) = TOp::Call(AsInt(APtr, 0, AInc*Index), AsInt(BPtr, 0, BInc*Index));
		}
		AsInt(BufferData, ResultOffset, 0) = TOp::Call(AsInt(APtr, 0, 0), AsInt(BPtr, 0, 0));
	}
}

template<typename T>
void CrossCompute(T* Result, T* A, T* B, int32 AInc, int32 BInc)
{
	T Temp[3];
	Temp[0] = A[1*AInc] * B[2*BInc] - A[2*AInc] * B[1*BInc];
	Temp[1] = A[2*AInc] * B[0*BInc] - A[0*AInc] * B[2*BInc];
	Temp[2] = A[0*AInc] * B[1*BInc] - A[1*AInc] * B[0*BInc];
	Result[0] = Temp[0];
	Result[1] = Temp[1];
	Result[2] = Temp[2];
}

// Specialization of BinaryEvaluate for Cross.
static void BinaryEvaluate(const FOpCross&, TArrayView<float> Buffer, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();

	// Ignores dimension, assuming dimension of 3 (we check this at creation of the op, not here at runtime)
	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, 3, AInc == 0, BInc == 0);
		CrossCompute(&AsFloat(BufferData, ResultOffset, 0), &AsFloat(BufferData, AOffset, 0), &AsFloat(BufferData, BOffset, 0), AInc, BInc);
	}
	else if (Type == EPreshader2Type::Double)
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, 3, AInc == 0, BInc == 0, /*bDouble=*/ true);
		CrossCompute(&AsDouble(BufferData, ResultOffset, 0), &AsDouble(BufferData, AOffset, 0), &AsDouble(BufferData, BOffset, 0), AInc, BInc);
	}
	else
	{
		BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, 3, AInc == 0, BInc == 0);
		CrossCompute(&AsInt(BufferData, ResultOffset, 0), &AsInt(BufferData, AOffset, 0), &AsInt(BufferData, BOffset, 0), AInc, BInc);
	}
}

// Specialization of BinaryEvaluate for Dot.  Accepts Dimension as a reference by design!
static void BinaryEvaluate(const FOpDot&, TArrayView<float> Buffer, EPreshader2Type Type, int32& Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();

	if (LIKELY(Type == EPreshader2Type::Float))
	{
		BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1);
		BoundsCheck(Buffer, BOffset, BInc ? Dimension : 1);
		BoundsCheck(Buffer, ResultOffset, 1);

		float DotSum = 0.0f;
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			DotSum += AsFloat(BufferData, AOffset, AInc*Index) * AsFloat(BufferData, BOffset, BInc*Index);
		}
		AsFloat(BufferData, ResultOffset, 0) = DotSum;
	}
	else
	{
		BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1, /*bDouble=*/ true);
		BoundsCheck(Buffer, BOffset, BInc ? Dimension : 1, /*bDouble=*/ true);
		BoundsCheck(Buffer, ResultOffset, 1, /*bDouble=*/ true);

		double DotSum = 0.0;
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			DotSum += AsDouble(BufferData, AOffset, AInc*Index) * AsDouble(BufferData, BOffset, BInc*Index);
		}
		AsDouble(BufferData, ResultOffset, 0) = DotSum;
	}

	// Override "Dimension" to 1, indicating output is a scalar.
	Dimension = 1;
}

// Predicate ops stage all results before writing any, so they stay correct for any overlap between inputs and the output, including broadcast
// scalars and inputs wider than the integer output (double comparisons), where computing component zero last isn't sufficient.
template<typename TOp>
static void LogicalUnaryEvaluate(TArrayView<float> Buffer, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 AInc)
{
	float* BufferData = Buffer.GetData();
	BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1);
	BoundsCheck(Buffer, ResultOffset, Dimension);

	int32 Results[4];
	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		Results[Index] = TOp::Call(AsInt(BufferData, AOffset, AInc*Index));
	}
	FMemory::Memcpy(BufferData + ResultOffset, Results, Dimension * sizeof(int32));
}

template<typename TOp>
static void LogicalBinaryEvaluate(TArrayView<float> Buffer, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();
	BoundsCheck(Buffer, ResultOffset, AOffset, BOffset, Dimension, AInc == 0, BInc == 0);

	int32 Results[4];
	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		Results[Index] = TOp::Call(AsInt(BufferData, AOffset, AInc*Index), AsInt(BufferData, BOffset, BInc*Index));
	}
	FMemory::Memcpy(BufferData + ResultOffset, Results, Dimension * sizeof(int32));
}

// NaN is checked explicitly, so IEEE comparison results hold regardless of the floating point compile mode.
template<typename TOp, typename T>
static FORCEINLINE int32 CompareComponent(T A, T B)
{
	if constexpr (std::is_floating_point_v<T>)
	{
		if (FMath::IsNaN(A) || FMath::IsNaN(B))
		{
			return TOp::bUnorderedResult ? 1 : 0;
		}
	}
	return TOp::Call(A, B) ? 1 : 0;
}

template<typename TOp>
static void CompareEvaluate(TArrayView<float> Buffer, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();
	const bool bDouble = Type == EPreshader2Type::Double;
	BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1, bDouble);
	BoundsCheck(Buffer, BOffset, BInc ? Dimension : 1, bDouble);
	BoundsCheck(Buffer, ResultOffset, Dimension);

	int32 Results[4];
	if (LIKELY(Type == EPreshader2Type::Float))
	{
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			Results[Index] = CompareComponent<TOp>(AsFloat(BufferData, AOffset, AInc*Index), AsFloat(BufferData, BOffset, BInc*Index));
		}
	}
	else if (bDouble)
	{
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			Results[Index] = CompareComponent<TOp>(AsDouble(BufferData, AOffset, AInc*Index), AsDouble(BufferData, BOffset, BInc*Index));
		}
	}
	else
	{
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			Results[Index] = CompareComponent<TOp>(AsInt(BufferData, AOffset, AInc*Index), AsInt(BufferData, BOffset, BInc*Index));
		}
	}
	FMemory::Memcpy(BufferData + ResultOffset, Results, Dimension * sizeof(int32));
}

static void SelectEvaluate(TArrayView<float> Buffer, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 ConditionOffset, int32 AOffset, int32 BOffset, int32 ConditionInc, int32 AInc, int32 BInc)
{
	float* BufferData = Buffer.GetData();
	const bool bDouble = Type == EPreshader2Type::Double;
	BoundsCheck(Buffer, ConditionOffset, ConditionInc ? Dimension : 1);
	BoundsCheck(Buffer, AOffset, AInc ? Dimension : 1, bDouble);
	BoundsCheck(Buffer, BOffset, BInc ? Dimension : 1, bDouble);
	BoundsCheck(Buffer, ResultOffset, Dimension, bDouble);

	// Values are copied as raw words, so the selected bits are preserved exactly, including NaN payloads and negative zero.
	const uint32* Words = (const uint32*)BufferData;
	uint32 Results[8];
	if (UNLIKELY(bDouble))
	{
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			int32 SourceOffset = AsInt(BufferData, ConditionOffset, ConditionInc*Index) ? AOffset + AInc*Index*2 : BOffset + BInc*Index*2;
			Results[Index*2 + 0] = Words[SourceOffset + 0];
			Results[Index*2 + 1] = Words[SourceOffset + 1];
		}
	}
	else
	{
		for (int32 Index = 0; Index < Dimension; ++Index)
		{
			Results[Index] = Words[AsInt(BufferData, ConditionOffset, ConditionInc*Index) ? AOffset + AInc*Index : BOffset + BInc*Index];
		}
	}
	FMemory::Memcpy(BufferData + ResultOffset, Results, Dimension * (bDouble ? sizeof(double) : sizeof(uint32)));
}

// OpEvaluate functions accept references to and modify Type, Dimension, and ResultOffset, as the subsequent op may reuse these.
static void OpEvaluate(const FOpConstant&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)
	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	const uint8* DataPtr = OpcodePtr + 3;
	int32 ElementSize = Type == EPreshader2Type::Double ? 8 : 4;
	int32 CopySize = Dimension * ElementSize;
	FMemory::Memcpy(&Buffer[ResultOffset], DataPtr, CopySize);

	OpcodePtr = DataPtr + CopySize;
}

static void OpFixup(const FOpConstant&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)
	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	const uint8* DataPtr = OpcodePtr + 3;
	int32 ElementSize = Type == EPreshader2Type::Double ? 8 : 4;
	int32 CopySize = Dimension * ElementSize;

	EmitConstantOp(PreshaderOut, Type, Dimension, ResultOffset, DataPtr);

	OpcodePtr = DataPtr + CopySize;
}

static void OpEvaluate(const FOpMove&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	float* BufferData = Buffer.GetData();

	uint8 CountData = OpcodePtr[0];
	ResultOffset = FetchOffset(OpcodePtr + 1);
	OpcodePtr += 3;

	// MoveNum and MoveSizes here are all one less than their actual count
	uint8 MoveNum = (CountData & 0x3);
	uint8 MoveSizes[4] =
	{
		((CountData >> 2) & 0x3),			// 2 bit first move size
		((CountData >> 4) & 0x3),			// 2 bit second move size
		((ResultOffset >> 15) & 0x1),		// 1 bit third move size
		0									// 0 bit implicit fourth move size
	};
	Type = (EPreshader2Type)(CountData >> 6);
	ResultOffset &= 0x7fff;
	Dimension = 0;

	if (UNLIKELY(Type == EPreshader2Type::Double))
	{
		// Need to copy to temporary array first to allow for in-place moves
		double Temp[4];

		// Less than or equals compares because MoveNum and MoveSizes are one less than the actual count.
		for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex, OpcodePtr += 2)
		{
			int32 SourceOffset = FetchOffset(OpcodePtr);
			BoundsCheck(Buffer, SourceOffset, MoveSizes[MoveIndex] + 1, /*bDouble=*/ true);

			for (int32 MoveWord = 0; MoveWord <= MoveSizes[MoveIndex]; ++MoveWord)
			{
				Temp[Dimension] = AsDouble(BufferData, SourceOffset, MoveWord);
				Dimension++;
			}
		}

		BoundsCheck(Buffer, ResultOffset, Dimension, /*bDouble=*/ true);
		FMemory::Memcpy(BufferData + ResultOffset, Temp, Dimension * sizeof(double));
	}
	else
	{
		// Need to copy to temporary array first to allow for in-place moves
		float Temp[4];

		// Less than or equals compares because MoveNum and MoveSizes are one less than the actual count.
		for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex, OpcodePtr += 2)
		{
			int32 SourceOffset = FetchOffset(OpcodePtr);
			BoundsCheck(Buffer, SourceOffset, MoveSizes[MoveIndex] + 1);

			for (int32 MoveWord = 0; MoveWord <= MoveSizes[MoveIndex]; ++MoveWord)
			{
				Temp[Dimension] = AsFloat(BufferData, SourceOffset, MoveWord);
				Dimension++;
			}
		}

		BoundsCheck(Buffer, ResultOffset, Dimension);
		FMemory::Memcpy(Buffer.GetData() + ResultOffset, Temp, Dimension * sizeof(float));
	}
}

static void OpFixup(const FOpMove&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(!"Attempting to fixup wrong version of Move op!  Use EmitMoveOpForFixup when using FixupAndCompress.");
	UE_ASSUME(false);
}

static void OpEvaluate(const FOpMoveForFixup&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(!"Attempting to evaluate wrong version of Move op!  Must call FixupAndCompress after using EmitMoveOpForFixup.");
	UE_ASSUME(false);
}

static void OpFixup(const FOpMoveForFixup&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	Dimension = OpcodePtr[0];
	ResultOffset = Remap[FetchOffset(OpcodePtr + 1)];
	uint8 ComponentStart = OpcodePtr[3];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;
	OpcodePtr += 4;

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;
	ResultOffset += ElementSizeInWords * ComponentStart;

	TArray<uint16, TFixedAllocator<4>> SourceOffsets;
	SourceOffsets.SetNumUninitialized(Dimension);
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr += 2)
	{
		SourceOffsets[RegisterIndex] = Remap[FetchOffset(OpcodePtr)];
	}
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr++)
	{
		SourceOffsets[RegisterIndex] += ElementSizeInWords * OpcodePtr[0];
	}

	EmitMoveOp(PreshaderOut, Type, ResultOffset, SourceOffsets);
}

static const uint8* FetchHashedMaterialParameterInfo(TArrayView<const FScriptName> Names, const uint8* OpcodePtr, FHashedMaterialParameterInfo& OutParameterInfo)
{
	// Parameter name
	uint16 NameIndex16;
	FetchDataValue(OpcodePtr, NameIndex16);
	OutParameterInfo.Name = Names[NameIndex16];

	// Other fields of FHashedMaterialParameterInfo
	FetchDataValue(OpcodePtr, OutParameterInfo.Index);
	FetchDataValue(OpcodePtr, OutParameterInfo.Association);

	return OpcodePtr;
}

// Should match "Fetch" function above, but just advances OpcodePtr without reading anything
static const uint8* SkipHashedMaterialParameterInfo(const uint8* OpcodePtr)
{
	const FHashedMaterialParameterInfo* Dummy = (const FHashedMaterialParameterInfo*)nullptr;
	return OpcodePtr + sizeof(uint16) + sizeof(Dummy->Index) + sizeof(Dummy->Association);
}

static const uint8* GetTextureParameter(const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, const uint8* OpcodePtr, const UTexture*& OutTexture, const USparseVolumeTexture*& OutSparseVolumeTexture)
{
	// Parameter info.
	FHashedMaterialParameterInfo ParameterInfo;
	OpcodePtr = FetchHashedMaterialParameterInfo(Names, OpcodePtr, ParameterInfo);

	// Other data.
	int32 TextureIndex;
	FetchDataValue(OpcodePtr, TextureIndex);

	OutTexture = nullptr;
	OutSparseVolumeTexture = nullptr;

	Context->GetTextureParameterValue(ParameterInfo, TextureIndex, OutTexture);
	if (!OutTexture)
	{
		Context->GetTextureParameterValue(ParameterInfo, TextureIndex, OutSparseVolumeTexture);
	}

	// Return new OpcodePtr, advanced during calls to FetchDataValue.
	return OpcodePtr;
}

static const uint8* SkipTextureParameter(const uint8* OpcodePtr)
{
	OpcodePtr = SkipHashedMaterialParameterInfo(OpcodePtr);
	return OpcodePtr + sizeof(int32);							// TextureIndex
}

static void OpEvaluate(const FOpRuntimeVirtualTextureUniform&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(Context);

	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	int32 WordCount = Dimension * (Type == EPreshader2Type::Float ? 1 : 2);
	BoundsCheck(Buffer, ResultOffset, WordCount);

	// Parameter info.
	FHashedMaterialParameterInfo ParameterInfo;
	OpcodePtr = FetchHashedMaterialParameterInfo(Names, OpcodePtr + 3, ParameterInfo);

	// Other data.
	int32 TextureIndex;
	int32 VectorIndex;
	FetchDataValue(OpcodePtr, TextureIndex);
	FetchDataValue(OpcodePtr, VectorIndex);

	const URuntimeVirtualTexture* Texture = nullptr;
	if (ParameterInfo.Name.IsNone() || !Context->MaterialRenderProxy || !Context->MaterialRenderProxy->GetTextureValue(ParameterInfo, &Texture, *Context))
	{
		Texture = GetIndexedTexture<URuntimeVirtualTexture>(Context->Material, TextureIndex);
	}
	if (Texture && VectorIndex != INDEX_NONE)
	{
		FVector4 Value = Texture->GetUniformParameter(VectorIndex);
		if (Type == EPreshader2Type::Float)
		{
			FVector4f ValueF = FVector4f(Value);
			FMemory::Memcpy(Buffer.GetData() + ResultOffset, &ValueF, Dimension * sizeof(float));
		}
		else
		{
			// Assume double types for runtime virtual textures are LWC.
			check(Type == EPreshader2Type::LWC);

			FDFVector4 ValueDF(Value);
			FMemory::Memcpy(Buffer.GetData() + ResultOffset,             &ValueDF.High[0], Dimension * sizeof(float));
			FMemory::Memcpy(Buffer.GetData() + ResultOffset + Dimension, &ValueDF.Low[0],  Dimension * sizeof(float));
		}
	}
	else
	{
		FMemory::Memset(Buffer.GetData() + ResultOffset, 0, WordCount * sizeof(float));
	}
}

static void OpFixup(const FOpRuntimeVirtualTextureUniform&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// We are emitting code here without explicitly calling the Emit function, so mark this as Preshader2 enabled
	EnablePreshader2(PreshaderOut);

	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	uint8 DimensionAndType = OpcodePtr[2];
	Type = (EPreshader2Type)(DimensionAndType >> 6);
	Dimension = DimensionAndType & 0x7;
	OpcodePtr += 3;

	// We can just append the data after the offset, which doesn't need fixup -- simpler than expanding the data to pass to the original emit function.
	const uint8* PayloadStart = OpcodePtr;

	OpcodePtr = SkipHashedMaterialParameterInfo(OpcodePtr);
	OpcodePtr += sizeof(int32) + sizeof(int32);		// TextureIndex, VectorIndex

	PreshaderOut.Data.Add((uint8)EPreshader2Opcode::RuntimeVirtualTextureUniform);
	AppendOffset(PreshaderOut.Data, ResultOffset);
	PreshaderOut.Data.Add(DimensionAndType);
	PreshaderOut.Data.Append(PayloadStart, OpcodePtr - PayloadStart);
}

void OpEvaluate(const FOpTexelSize&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(Context);

	float* BufferData = Buffer.GetData();

	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	BoundsCheck(Buffer, ResultOffset, Dimension);

	const UTexture* Texture;
	const USparseVolumeTexture* SparseVolumeTexture;
	OpcodePtr = GetTextureParameter(Context, Names, OpcodePtr + 3, Texture, SparseVolumeTexture);

	uint32 Sizes[3];
	if (Texture && Texture->GetResource())
	{
		Sizes[0] = Texture->GetResource()->GetSizeX();
		Sizes[1] = Texture->GetResource()->GetSizeY();
		Sizes[2] = Texture->GetResource()->GetSizeZ();
	}
	else if (SparseVolumeTexture)
	{
		Sizes[0] = SparseVolumeTexture->GetSizeX();
		Sizes[1] = SparseVolumeTexture->GetSizeY();
		Sizes[2] = SparseVolumeTexture->GetSizeZ();
	}
	else
	{
		for (int32 Index = 0; Index < Dimension; Index++)
		{
			AsFloat(BufferData, ResultOffset, Index) = 0.0f;
		}
		return;
	}

	for (int32 Index = 0; Index < Dimension; Index++)
	{
		AsFloat(BufferData, ResultOffset, Index) = 1.0f / (float)Sizes[Index];
	}
}

void OpEvaluate(const FOpTextureSize&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(Context);

	float* BufferData = Buffer.GetData();

	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	BoundsCheck(Buffer, ResultOffset, Dimension);

	const UTexture* Texture;
	const USparseVolumeTexture* SparseVolumeTexture;
	OpcodePtr = GetTextureParameter(Context, Names, OpcodePtr + 3, Texture, SparseVolumeTexture);

	uint32 Sizes[3];
	if (Texture && Texture->GetResource())
	{
		Sizes[0] = Texture->GetResource()->GetSizeX();
		Sizes[1] = Texture->GetResource()->GetSizeY();
		Sizes[2] = Texture->GetResource()->GetSizeZ();
	}
	else if (SparseVolumeTexture)
	{
		Sizes[0] = SparseVolumeTexture->GetSizeX();
		Sizes[1] = SparseVolumeTexture->GetSizeY();
		Sizes[2] = SparseVolumeTexture->GetSizeZ();
	}
	else
	{
		for (int32 Index = 0; Index < Dimension; Index++)
		{
			AsFloat(BufferData, ResultOffset, Index) = 0.0f;
		}
		return;
	}

	for (int32 Index = 0; Index < Dimension; Index++)
	{
		AsFloat(BufferData, ResultOffset, Index) = (float)Sizes[Index];
	}
}

static void FixupTextureOp(EPreshader2Opcode Opcode, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// We are emitting code here without explicitly calling the Emit function, so mark this as Preshader2 enabled
	EnablePreshader2(PreshaderOut);

	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	uint8 DimensionAndType = OpcodePtr[2];
	Type = (EPreshader2Type)(DimensionAndType >> 6);
	Dimension = DimensionAndType & 0x7;
	OpcodePtr += 3;

	// We can just append the data after the offset, which doesn't need fixup -- simpler than expanding the data to pass to the original emit function.
	const uint8* PayloadStart = OpcodePtr;

	OpcodePtr = SkipTextureParameter(OpcodePtr);

	PreshaderOut.Data.Add((uint8)Opcode);
	AppendOffset(PreshaderOut.Data, ResultOffset);
	PreshaderOut.Data.Add(DimensionAndType);
	PreshaderOut.Data.Append(PayloadStart, OpcodePtr - PayloadStart);
}

static void OpFixup(const FOpTexelSize&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	FixupTextureOp(EPreshader2Opcode::TexelSize, PreshaderOut, Remap, OpcodePtr, Type, Dimension, ResultOffset);
}

static void OpFixup(const FOpTextureSize&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	FixupTextureOp(EPreshader2Opcode::TextureSize, PreshaderOut, Remap, OpcodePtr, Type, Dimension, ResultOffset);
}

// TODO
void OpEvaluate(const FOpExternalTextureCoordinateOffset&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpEvaluate(const FOpExternalTextureCoordinateScaleRotation&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpEvaluate(const FOpSparseVolumeTextureUniform&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }

void OpFixup(const FOpExternalTextureCoordinateOffset&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpFixup(const FOpExternalTextureCoordinateScaleRotation&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpFixup(const FOpSparseVolumeTextureUniform&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }

static void OpEvaluate(const FOpUnpackBool&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), PackedBitOffset(2), Dimension(1)
	ResultOffset = FetchOffset(OpcodePtr);
	int32 PackedBitOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	int32 WordOffset = PackedBitOffset >> 5;
	int32 BitOffset = PackedBitOffset & 31;
	check(BitOffset + Dimension <= 32);
	BoundsCheck(Buffer, WordOffset, 1);
	BoundsCheck(Buffer, ResultOffset, Dimension);

	float* BufferData = Buffer.GetData();
	uint32 Bits = (uint32)AsInt(BufferData, WordOffset, 0) >> BitOffset;

	int32 Results[4];
	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		Results[Index] = (int32)((Bits >> Index) & 1u);
	}
	FMemory::Memcpy(BufferData + ResultOffset, Results, Dimension * sizeof(int32));
}

static void OpFixup(const FOpUnpackBool&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	uint16 PackedBitOffset = Remap[FetchOffset(OpcodePtr + 2)];
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	EmitUnpackBoolOp(PreshaderOut, (uint8)Dimension, (uint16)ResultOffset, PackedBitOffset);
}

static void OpEvaluate(const FOpPackBool&, const FMaterialRenderContext* Context, TArrayView<const FScriptName> Names, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), PackedBitOffset(2), SourceOffset(2), Dimension(1)
	int32 PackedBitOffset = FetchOffset(OpcodePtr);
	int32 SourceOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	// The destination is a packed location, not a register a following op could reuse.
	ResultOffset = INDEX_NONE;

	int32 WordOffset = PackedBitOffset >> 5;
	int32 BitOffset = PackedBitOffset & 31;
	check(BitOffset + Dimension <= 32);
	BoundsCheck(Buffer, SourceOffset, Dimension);
	BoundsCheck(Buffer, WordOffset, 1);

	float* BufferData = Buffer.GetData();
	uint32 Bits = 0;
	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		Bits |= ((uint32)AsInt(BufferData, SourceOffset, Index) & 1u) << Index;
	}

	// Neighboring bits may belong to other values, so only the bits for this value are replaced.
	uint32 FieldMask = ((1u << Dimension) - 1u) << BitOffset;
	uint32& Word = (uint32&)AsInt(BufferData, WordOffset, 0);
	Word = (Word & ~FieldMask) | (Bits << BitOffset);
}

static void OpFixup(const FOpPackBool&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	uint16 PackedBitOffset = Remap[FetchOffset(OpcodePtr)];
	uint16 SourceOffset = Remap[FetchOffset(OpcodePtr + 2)];
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	ResultOffset = INDEX_NONE;
	OpcodePtr += 5;

	EmitPackBoolOp(PreshaderOut, (uint8)Dimension, PackedBitOffset, SourceOffset);
}


// Unary opcode variants.
// Reuse:				Opcode(1)  													ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset
// InPlace:				Opcode(1)  ResultOffset(2)  Dimension+Type(1)				AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  Dimension+Type(1)
// Does not sanitize Dimension in case custom implementation stores extra data in that byte!  Client evaluate function should remove junk high bits from Dimension.
#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																																	\
		OpcodePtr += 2;									/* Skip to AOffset */																							\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */												\
		ResultOffset = FetchOffset(ResultSrc);																															\
		AOffset = FetchOffset(OpcodePtr);																																\
		Dimension = OpcodePtr[2];						/* Dimension value which may include extra payload */															\
		Type = (EPreshader2Type)(Dimension >> 6);																														\
		OpcodePtr += 3;																																					\
	case EPreshader2Opcode::OP_NAME ## _Reuse:																															\
		UnaryEvaluate<FOp ## OP_NAME, ALLOW_INTEGER>(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset);												\
		Dimension = Dimension & 7;						/* Dimension that's preserved across loop iterations, with payload removed */									\
		break;

// The Cast op is the only unary op that includes a separate destination type, which the source type is converted to, but there's no payload to store the type for
// "Reuse" variations, so it's pulled from the opcode.  We subtract the opcode from the first "Cast_Reuse" opcode to extract the type and add it to the Dimension,
// where it is stored in the other versions of the opcode.  To reduce code size bloat, we technically only need a case for the last version of the opcode, so we
// fall through in the prior cases, and the other two opcodes only produce the "case" statement.
#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) \
	case EPreshader2Opcode::OP_NAME: [[fallthrough]];

#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																																		\
		UnaryEvaluate<FOpCast, true>(DataContext.ResultsBuffer, Type, Dimension | (((uint8)Opcode - (uint8)EPreshader2Opcode::Cast_Reuse) << 4), ResultOffset, AOffset);	\
		break;

// Opcode(1)  ResultOffset(2)  AOffset(2)  Dimension+Type(1).
// Does not sanitize Dimension in case custom implementation stores extra data in that byte!  Client evaluate function should remove junk high bits from Dimension.
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																			\
		ResultOffset = FetchOffset(OpcodePtr);																	\
		AOffset = FetchOffset(OpcodePtr + 2);																	\
		Dimension = OpcodePtr[4];																				\
		OpcodePtr += 5;																							\
		Type = (EPreshader2Type)(Dimension >> 6);																\
		UnaryEvaluate(FOp ## OP_NAME(), DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset);		\
		break;

// Commutative binary opcode variants
// Reuse:				Opcode(1)  BOffset+BInc(2)														ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, AInc 1
// InPlace:				Opcode(1)  ResultOffset(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)				AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)
// ConstReuse:			Opcode(1)  BData(N)																ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, BInc 1, AInc 1
// ConstReuseScalar:	Opcode(1)  BData(N)																ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, BInc 0, AInc 1
// ConstInPlace:		Opcode(1)  ResultOffset(2)  Dimension+Type+AInc+BInc+Swapped(1)  BData(N)		AOffset same as ResultOffset, Swapped flag only matters for non-commutative
// ConstDefault:		Opcode(1)  ResultOffset(2)  AOffset(2)  Dimension+Type+AInc+BInc+Swapped(1)  BData(N)
//
// SWAPPED_VAR allows conditionally compiling in code to support swapping of arguments for non-commutative ops.  Either an ignored local variable
// definition which will get dead stripped by the compiler, or the existing Swapped value to be propagated to the evaluation function.
#define PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, SWAPPED_VAR) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		BinaryEvaluate<FOp ## OP_NAME, ALLOW_INTEGER>(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);	\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstReuse:																			\
		AInc = 1;																											\
		BInc = 1;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstReuseScalar:																	\
		AInc = 1;																											\
		BInc = 0;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _Const:																				\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _ConstInPlace:	/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		{ SWAPPED_VAR = (Dimension >> 3) & 1; }			/* Whether to swap is stored in dimension */						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)																		\
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, int32 SwappedIgnore)												\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryEvaluateConst<FOp ## OP_NAME, ALLOW_INTEGER, false>(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, 0);	\
		break;

// Non-commutative binary adds two opcode variants to the shared binary ops above
// ConstSwapReuse:			Opcode(1)  BData(N)				ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, BInc 1, AInc 1
// ConstSwapReuseScalar:	Opcode(1)  BData(N)				ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, BInc 0, AInc 1
#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER) \
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, Swapped)															\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryEvaluateConst<FOp ## OP_NAME, ALLOW_INTEGER, true>(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, Swapped);	\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuse:																		\
		AInc = 1;																											\
		BInc = 1;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuseScalar:																\
		AInc = 1;																											\
		BInc = 0;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;

// Opcode(1)  ResultOffset(2)  AOffset(2)  BOffset(2)  Dimension+Type(1)
#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																								\
		ResultOffset = FetchOffset(OpcodePtr);																						\
		AOffset = FetchOffset(OpcodePtr + 2);																						\
		BOffset = FetchOffset(OpcodePtr + 4);																						\
		Dimension = OpcodePtr[6];																									\
		Type = (EPreshader2Type)(Dimension >> 6);																					\
		AInc = (Dimension >> 5) & 1;																								\
		BInc = (Dimension >> 4) & 1;																								\
		Dimension = Dimension & 7;																									\
		OpcodePtr += 7;																												\
		BinaryEvaluate(FOp ## OP_NAME(), DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);	\
		break;

// Fully custom evaluation
#define PRESHADER2_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																												\
		OpEvaluate(FOp ## OP_NAME(), MaterialContext, DataContext.Names, DataContext.ResultsBuffer, OpcodePtr, Type, Dimension, ResultOffset);		\
		break;

// Logical unary opcode variants.  Inputs and outputs are always integer predicates, so no type is stored.
// Reuse:				Opcode(1)													ResultOffset/Dimension used from previous op, AOffset same as ResultOffset, AInc 1
// InPlace:				Opcode(1)  ResultOffset(2)  Dimension+AInc(1)				AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  Dimension+AInc(1)
#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\
	OP_NAME ## _Evaluate:																									\
		LogicalUnaryEvaluate<FOp ## OP_NAME>(DataContext.ResultsBuffer, Dimension, ResultOffset, AOffset, AInc);			\
		Type = EPreshader2Type::Integer;																					\
		break;

// Logical binary opcode variants.  Inputs and outputs are always integer predicates, so no type is stored.
// Reuse:				Opcode(1)  BOffset+BInc(2)										ResultOffset/Dimension used from previous op, AOffset same as ResultOffset, AInc 1
// InPlace:				Opcode(1)  ResultOffset(2)  BOffset+BInc(2)  Dimension+AInc(1)	AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  BOffset+BInc(2)  Dimension+AInc(1)
#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		LogicalBinaryEvaluate<FOp ## OP_NAME>(DataContext.ResultsBuffer, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);	\
		Type = EPreshader2Type::Integer;																					\
		break;

// Comparison opcode variants.  The stored type is the input type.  The result is always an integer predicate, and Type is updated to match,
// so a following reuse op decodes the result correctly.
// Reuse:				Opcode(1)  BOffset+BInc(2)											ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, AInc 1
// InPlace:				Opcode(1)  ResultOffset(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)	AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)
#define PRESHADER2_COMPARE_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		CompareEvaluate<FOp ## OP_NAME>(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);	\
		Type = EPreshader2Type::Integer;																					\
		break;

// Select opcode variants.  A is the value selected when the condition is non-zero.
// Reuse:				Opcode(1)  ConditionOffset+ConditionInc(2)  BOffset+BInc(2)												ResultOffset/Dimension/Type used from previous op, AOffset same as ResultOffset, AInc 1
// InPlace:				Opcode(1)  ResultOffset(2)  ConditionOffset+ConditionInc(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)		AOffset same as ResultOffset
// Default:				Opcode(1)  ResultOffset(2)  AOffset(2)  ConditionOffset+ConditionInc(2)  BOffset+BInc(2)  Dimension+Type+AInc(1)
#define PRESHADER2_SELECT_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		ConditionOffset = FetchOffset(OpcodePtr);																			\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		OpcodePtr += 4;									/* Skip over ConditionOffset and BOffset */							\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		ConditionOffset = FetchOffset(OpcodePtr + 2);																		\
		BOffset = FetchOffset(OpcodePtr + 4);																				\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
	OP_NAME ## _Evaluate:																									\
		ConditionInc = (ConditionOffset >> 15) & 1;																			\
		ConditionOffset &= 0x7fff;																							\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		SelectEvaluate(DataContext.ResultsBuffer, Type, Dimension, ResultOffset, ConditionOffset, AOffset, BOffset, ConditionInc, AInc, BInc);	\
		break;


void Evaluate(UE::Shader::FPreshaderDataContext& DataContext, const FMaterialRenderContext* MaterialContext)
{
	const uint8* OpcodePtr = DataContext.Ptr;
	const uint8* OpcodeEnd = DataContext.EndPtr;

	// Variables that are preserved between loop iterations, for "Reuse" opcode variants
	EPreshader2Type Type = EPreshader2Type::Float;
	int32 Dimension = 0;
	int32 ResultOffset = 0;

	while (OpcodePtr < OpcodeEnd)
	{
		const EPreshader2Opcode Opcode = (EPreshader2Opcode)*OpcodePtr;
		OpcodePtr++;

		// When an operation is set to "reuse", the result offset from the previous loop iteration is used as both input and output.
		// Initialize these to the same, in case we hit that code path.
		int32 AOffset = ResultOffset;

		// When an operation is set to "in place", the result and first argument will both be fetched from the same address.
		// Store a copy of the original address before it gets advanced, in case we hit that code path.  These two statements
		// outside the switch statement avoid the need for extra branches for every switch case where fallthrough is used,
		// reducing code size.
		const uint8* ResultSrc = OpcodePtr;

		// Temporaries, to reduce clutter in the case statement macros
		int32 BOffset;
		int32 AInc;
		int32 BInc;
		int32 Swapped;
		int32 ConditionOffset;
		int32 ConditionInc;

		switch (Opcode)
		{
			#include "Shader/Preshader2Opcodes.inl"
		}
	}
}

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_BINARY_OP_NONCOMM
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_BINARY_OP_SHARED
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP

// --------------------------------------------------------------------------------------------------------------------------------------------------------
//
//	Opcode construction logic
//
// --------------------------------------------------------------------------------------------------------------------------------------------------------
static void AppendOffset(TMemoryImageArray<uint8>& Opcodes, uint16 Offset)
{
	Opcodes.Add((uint8)Offset);
	Opcodes.Add((uint8)(Offset >> 8));
}

// Appends an offset with the per component increment in the high bit, zero for scalars.
static void AppendOffsetAndInc(TMemoryImageArray<uint8>& Opcodes, uint16 Offset, bool bScalar)
{
	check(Offset < 0x8000);
	AppendOffset(Opcodes, Offset | (bScalar ? 0 : 1u << 15));
}

static int32 AppendImmediateConstant(TMemoryImageArray<uint8>& Opcodes, EPreshader2Type Type, uint8 Dimension, const void* Data)
{
	int32 TypeSize = Type == EPreshader2Type::Double ? 8 : 4;
	Opcodes.Append((const uint8*)Data, TypeSize * Dimension);
	return TypeSize * Dimension;
}

static void EnablePreshader2(UE::Shader::FPreshaderData& PreshaderData)
{
	if (!PreshaderData.bPreshader2)
	{
		// Make sure no one previously attempted to add non-preshader2 data to the array
		check(PreshaderData.Data.IsEmpty());

		PreshaderData.bPreshader2 = true;
	}
}

// "DestType" only matters for the Cast op.
void EmitUnaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, bool bReuse, EPreshader2Type DestType)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a Unary opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(Op >= EPreshader2Opcode::UnaryFirst && Op <= EPreshader2Opcode::UnaryLast);
	check(Op >= EPreshader2Opcode::UnaryCustom || (((int32)Op - (int32)EPreshader2Opcode::UnaryFirst) % 3 == 0));
	check((Op < EPreshader2Opcode::UnaryNoInt || Type != EPreshader2Type::Integer));
	check(Type != EPreshader2Type::LWC);

	// Length of a single component "vector" is equivalent to Abs, just swap in that opcode.
	if (Op == EPreshader2Opcode::Length && Dimension == 1)
	{
		Op = EPreshader2Opcode::Abs;
	}

	if (Op == EPreshader2Opcode::Length)
	{
		PreshaderData.Data.Add((uint8)Op);
		AppendOffset(PreshaderData.Data, ResultOffset);
		AppendOffset(PreshaderData.Data, AOffset);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6));
	}
	else if (bReuse)
	{
		if (Op == EPreshader2Opcode::Cast)
		{
			PreshaderData.Data.Add((uint8)Op + 2 + (uint8)DestType);	// Reuse previous result variant, with DestType embedded into opcode
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 2);						// Reuse previous result variant
		}
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);							// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);						// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);

		if (Op == EPreshader2Opcode::Cast)
		{
			// Shouldn't emit a cast to the same type
			check(Type != DestType);
			PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6) | ((uint8)DestType << 4));
		}
		else
		{
			PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6));
		}
	}
}

void EmitBinaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a Binary opcode, and isn't a variant.  The first opcode in each group of 7 or 9 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(Op >= EPreshader2Opcode::BinaryFirst && Op <= EPreshader2Opcode::BinaryLast);
	check(Op >= EPreshader2Opcode::BinaryCustom ||
		(Op < EPreshader2Opcode::BinaryNonCommutative && (((int32)Op - (int32)EPreshader2Opcode::BinaryFirst) % 7 == 0)) ||
		(Op >= EPreshader2Opcode::BinaryNonCommutative && (((int32)Op - (int32)EPreshader2Opcode::BinaryNonCommutative) % 9 == 0)));
	check((Op < EPreshader2Opcode::BinaryNoInt || Type != EPreshader2Type::Integer));
	check(Type != EPreshader2Type::LWC);

	if (Op == EPreshader2Opcode::Dot || Op == EPreshader2Opcode::Cross)
	{
		// Cross only works with dimension 3.
		check(Op != EPreshader2Opcode::Cross || Dimension == 3);

		PreshaderData.Data.Add((uint8)Op);
		AppendOffset(PreshaderData.Data, ResultOffset);
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffset(PreshaderData.Data, BOffset);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : (uint8)1 << 5) | (bBScalar ? 0 : (uint8)1 << 4));
	}
	else if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's type is taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		AppendOffset(PreshaderData.Data, BOffset | (bBScalar ? 0 : 1u << 15));		// Increment per component is zero for scalar
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffset(PreshaderData.Data, BOffset | (bBScalar ? 0 : 1u << 15));
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

int32 EmitBinaryConstOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, const void* BData, bool bAScalar, bool bBScalar, bool bReuse, bool bSwapped)
{
	int32 ResultConstantSize;

	EnablePreshader2(PreshaderData);

	// Make sure this is a Binary opcode, and isn't a variant.  The first opcode in each group of 7 or 9 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(Op >= EPreshader2Opcode::BinaryFirst && Op < EPreshader2Opcode::BinaryCustom);
	check(Op >= EPreshader2Opcode::BinaryCustom ||
		(Op < EPreshader2Opcode::BinaryNonCommutative && (((int32)Op - (int32)EPreshader2Opcode::BinaryFirst) % 7 == 0)) ||
		(Op >= EPreshader2Opcode::BinaryNonCommutative && (((int32)Op - (int32)EPreshader2Opcode::BinaryNonCommutative) % 9 == 0)));
	check((Op < EPreshader2Opcode::BinaryNoInt || Type != EPreshader2Type::Integer));
	check(Type != EPreshader2Type::LWC);

	// Commutative ops don't include swap variations, so clear the swap flag if set.
	if (Op < EPreshader2Opcode::BinaryNonCommutative)
	{
		bSwapped = false;
	}

	if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's type is taken from the previous op.
		check(bAScalar == false);

		if (bSwapped)
		{
			PreshaderData.Data.Add((uint8)Op + (bBScalar ? 8 : 7));					// Swapped const reuse previous variant, vector or scalar constant
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + (bBScalar ? 6 : 5));					// Const reuse previous variant, vector or scalar constant
		}
		ResultConstantSize = AppendImmediateConstant(PreshaderData.Data, Type, bBScalar ? 1 : Dimension, BData);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op + 3);									// Const default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 4);									// Const in place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);

		// Emit an increment of zero for scalar, one for vector.
		PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5) | (bBScalar ? 0 : 1u << 4) | (bSwapped ? 1u << 3 : 0));

		ResultConstantSize = AppendImmediateConstant(PreshaderData.Data, Type, bBScalar ? 1 : Dimension, BData);
	}

	return ResultConstantSize;
}

void EmitConstantOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, const void* Data)
{
	EnablePreshader2(PreshaderData);

	check(Dimension <= 4 && Dimension >= 1);
	check(Type != EPreshader2Type::LWC);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::Constant);
	AppendOffset(PreshaderData.Data, ResultOffset);
	PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6));

	AppendImmediateConstant(PreshaderData.Data, Type, Dimension, Data);
}

// SourceOffsets contains the offsets of individual components to be moved.  If any are adjacent, the moves can be combined.
void EmitMoveOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultOffset, TConstArrayView<uint16> SourceOffsets)
{
	EnablePreshader2(PreshaderData);
	check(!PreshaderData.bPreFixup);

	check(SourceOffsets.Num() <= 4 && SourceOffsets.Num() >= 1);
	check(Type != EPreshader2Type::LWC);

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;

	// Validate offsets for double -- all offsets must be even!
	if (Type == EPreshader2Type::Double)
	{
		check((ResultOffset & 1) == 0);

		for (int32 Index = 0; Index < SourceOffsets.Num(); ++Index)
		{
			check((SourceOffsets[Index] & 1) == 0);
		}
	}

	// Move Sizes default to 1, so unused move sizes can have one subtracted and produce zero.
	uint8 MoveSizes[4] = { 1, 1, 1, 1 };
	uint16 MoveOffsets[4];
	uint8 MoveNum = 0;

	// Add first move
	MoveSizes[0] = 1;
	MoveOffsets[0] = SourceOffsets[0];
	MoveNum++;

	for (int32 Index = 1; Index < SourceOffsets.Num(); ++Index)
	{
		if (SourceOffsets[Index] == MoveOffsets[MoveNum - 1] + ElementSizeInWords * MoveSizes[MoveNum - 1])
		{
			// Add to existing move
			MoveSizes[MoveNum - 1]++;
		}
		else
		{
			// Start a new move
			MoveSizes[MoveNum] = 1;
			MoveOffsets[MoveNum] = SourceOffsets[Index];
			MoveNum++;
		}
	}

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::Move);

	// For compression, MoveNum and move sizes have one subtracted.  This allows the first and second move size to fit in 2 bits, and the
	// third move size (which can be 1 or 2 elements) to fit in 1 bit.  No fourth move size is required, as it can at most be 1 element.
	PreshaderData.Data.Add(((uint8)Type << 6) | (MoveNum - 1) | ((MoveSizes[0] - 1) << 2) | ((MoveSizes[1] - 1) << 4));

	AppendOffset(PreshaderData.Data, ResultOffset | ((MoveSizes[2] - 1u) << 15));

	for (int32 Index = 0; Index < MoveNum; ++Index)
	{
		AppendOffset(PreshaderData.Data, MoveOffsets[Index]);
	}
}

void EmitMoveOpForFixup(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultRegister, uint8 ResultComponent, TConstArrayView<uint16> Registers, TConstArrayView<uint8> Components)
{
	EnablePreshader2(PreshaderData);
	check(PreshaderData.bPreFixup);

	check(Registers.Num() <= 4 && Registers.Num() >= 1 && Registers.Num() == Components.Num());
	check(Type != EPreshader2Type::LWC);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::MoveForFixup);
	PreshaderData.Data.Add(((uint8)Type << 6) | Registers.Num());

	AppendOffset(PreshaderData.Data, ResultRegister);
	PreshaderData.Data.Add(ResultComponent);

	for (int32 Index = 0; Index < Registers.Num(); ++Index)
	{
		AppendOffset(PreshaderData.Data, Registers[Index]);
	}
	PreshaderData.Data.Append(Components);
}

void EmitLogicalOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a logical opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	check(Op >= EPreshader2Opcode::LogicalFirst && Op <= EPreshader2Opcode::LogicalLast);
	check(((int32)Op - (int32)EPreshader2Opcode::LogicalFirst) % 3 == 0);
	check(Dimension >= 1 && Dimension <= 4);

	const bool bUnary = Op == EPreshader2Opcode::Not;

	if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's dimension is taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		if (!bUnary)
		{
			AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		}
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		if (!bUnary)
		{
			AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		}
		PreshaderData.Data.Add(Dimension | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitCompareOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a comparison opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	check(Op >= EPreshader2Opcode::CompareFirst && Op <= EPreshader2Opcode::CompareLast);
	check(((int32)Op - (int32)EPreshader2Opcode::CompareFirst) % 3 == 0);
	check(Dimension >= 1 && Dimension <= 4);
	check(Type != EPreshader2Type::LWC);
	check(Type != EPreshader2Type::Double || PreshaderData.bPreFixup || (((AOffset | BOffset) & 1) == 0));

	if (bReuse)
	{
		// The previous result is the first argument, with Type and Dimension also taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitSelectOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 ConditionOffset, uint16 AOffset, uint16 BOffset, bool bConditionScalar, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	check(Dimension >= 1 && Dimension <= 4);
	check(Type != EPreshader2Type::LWC);
	check(Type != EPreshader2Type::Double || PreshaderData.bPreFixup || (((ResultOffset | AOffset | BOffset) & 1) == 0));

	if (bReuse)
	{
		// The previous result is the first value argument, with Type and Dimension also taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select_Reuse);
		AppendOffsetAndInc(PreshaderData.Data, ConditionOffset, bConditionScalar);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select);
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select_InPlace);
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffsetAndInc(PreshaderData.Data, ConditionOffset, bConditionScalar);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitUnpackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 ResultOffset, uint16 PackedBitOffset)
{
	EnablePreshader2(PreshaderData);

	// Pre-fixup, PackedBitOffset is a register index rather than a bit offset.
	check(Dimension >= 1 && Dimension <= 4);
	check(PreshaderData.bPreFixup || (PackedBitOffset & 31) + Dimension <= 32);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::UnpackBool);
	AppendOffset(PreshaderData.Data, ResultOffset);
	AppendOffset(PreshaderData.Data, PackedBitOffset);
	PreshaderData.Data.Add(Dimension);
}

void EmitPackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 PackedBitOffset, uint16 SourceOffset)
{
	EnablePreshader2(PreshaderData);

	check(Dimension >= 1 && Dimension <= 4);
	check(PreshaderData.bPreFixup || (PackedBitOffset & 31) + Dimension <= 32);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::PackBool);
	AppendOffset(PreshaderData.Data, PackedBitOffset);
	AppendOffset(PreshaderData.Data, SourceOffset);
	PreshaderData.Data.Add(Dimension);
}

void EmitTextureOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, const FHashedMaterialParameterInfo& HashedSourceParameterInfo, int32 TextureIndex, int32 UniformIndex)
{
	EnablePreshader2(PreshaderData);

	check(Op >= EPreshader2Opcode::TextureFirst && Op <= EPreshader2Opcode::TextureLast);
	PreshaderData.Data.Add((uint8)Op);
	AppendOffset(PreshaderData.Data, ResultOffset);
	PreshaderData.Data.Add(Dimension | ((uint8)Type << 6));

	// Material parameter info
	PreshaderData.Write(HashedSourceParameterInfo);

	// Other data
	PreshaderData.Write(TextureIndex);

	if (Op == EPreshader2Opcode::RuntimeVirtualTextureUniform)
	{
		PreshaderData.Write(UniformIndex);
	}
}


// --------------------------------------------------------------------------------------------------------------------------------------------------------
//
//	FixupAndCompress implementation.
//
// --------------------------------------------------------------------------------------------------------------------------------------------------------

// FixupAndCompress emits new opcodes with remapped offsets, and attempts to emit compressed opcodes where possible.
#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																														\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																										\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																										\
		Dimension = OpcodePtr[4];								/* Dimension value which may include extra payload */										\
		Type = EPreshader2Type(Dimension >> 6);																												\
		DestType = EPreshader2Type((Dimension >> 4) & 0x3);		/* DestType is included in payload for Cast operation */									\
		Dimension = Dimension & 7;								/* Dimension with payload removed */														\
		OpcodePtr += 5;																																		\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension);			\
		EmitUnaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, bReuse, DestType);														\
		break;

// FixupAndCompress should be passed input with unique registers, where reuse cannot occur, so we can leave these macros empty.
#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME)
#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME)

// Can reuse PRESHADER2_UNARY_OP
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) PRESHADER2_UNARY_OP(OP_NAME, false)

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension);		\
		EmitBinaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);		\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _Const:																				\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Swapped = (Dimension >> 3) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;					\
		OpcodePtr += EmitBinaryConstOp(PreshaderOut, EPreshader2Opcode::OP_NAME, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc==0, BInc==0, bReuse, !!Swapped);	\
		break;

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER) PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)

#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = Remap[FetchOffset(OpcodePtr + 4)];																		\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		EmitBinaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0);				\
		break;

#define PRESHADER2_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		OpFixup(FOp ## OP_NAME(), PreshaderOut, Remap, OpcodePtr, Type, Dimension, ResultOffset);							\
		break;

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		Dimension = OpcodePtr[4];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		Type = EPreshader2Type::Integer;																					\
		OpcodePtr += 5;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitLogicalOp(PreshaderOut, Opcode, Dimension, ResultOffset, AOffset, 0, AInc==0, false, bReuse);					\
		break;

#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		Type = EPreshader2Type::Integer;																					\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitLogicalOp(PreshaderOut, Opcode, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);			\
		break;

// Reuse depends on the previous result matching the input type, while the type remembered for the next op is the integer result type.
#define PRESHADER2_COMPARE_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitCompareOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);		\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_SELECT_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		ConditionOffset = FetchOffset(OpcodePtr + 4);	/* Need to do Remap below after removing increments from values */	\
		BOffset = FetchOffset(OpcodePtr + 6);																				\
		Dimension = OpcodePtr[8];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		ConditionInc = (ConditionOffset >> 15) & 1;																			\
		ConditionOffset = Remap[ConditionOffset & 0x7fff];																	\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 9;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitSelectOp(PreshaderOut, Type, Dimension, ResultOffset, ConditionOffset, AOffset, BOffset, ConditionInc==0, AInc==0, BInc==0, bReuse);	\
		break;


void FixupAndCompress(UE::Shader::FPreshaderData& PreshaderOut, const UE::Shader::FPreshaderData& PreshaderIn, TConstArrayView<uint16> Remap)
{
	check(&PreshaderOut != &PreshaderIn && PreshaderOut.Data.IsEmpty());

	// If empty (no opcodes generated), bPreshader2 won't have been set.
	check(PreshaderIn.bPreshader2 || PreshaderIn.Data.IsEmpty());

	const uint8* OpcodePtr = PreshaderIn.Data.GetData();
	const uint8* OpcodeEnd = OpcodePtr + PreshaderIn.Data.Num();

	// Variables that are preserved between loop iterations, for "Reuse" opcode variants
	EPreshader2Type PreviousType = EPreshader2Type::Float;
	int32 PreviousDimension = 0;
	int32 PreviousResultOffset = 0;

	while (OpcodePtr < OpcodeEnd)
	{
		const EPreshader2Opcode Opcode = (EPreshader2Opcode)*OpcodePtr;
		OpcodePtr++;

		// Temporaries, to reduce clutter in the case statement macros
		EPreshader2Type Type = EPreshader2Type::Float;
		int32 Dimension = 0;
		int32 ResultOffset = 0;
		int32 AOffset;
		int32 BOffset;
		int32 AInc;
		int32 BInc;
		int32 Swapped;
		int32 ConditionOffset;
		int32 ConditionInc;
		bool bReuse;
		EPreshader2Type DestType;

		switch (Opcode)
		{
			#include "Shader/Preshader2Opcodes.inl"

		default:
			check(!"Invalid in-place or reuse opcode variant passed to UE::Preshader2::FixupAndCompress!");
			UE_ASSUME(false);
		}

		PreviousType = Type;
		PreviousDimension = Dimension;
		PreviousResultOffset = ResultOffset;
	}

	// Copy other fields.
	PreshaderOut.bPreshader2 = PreshaderIn.bPreshader2;
	PreshaderOut.Preshader2TemporarySize = PreshaderIn.Preshader2TemporarySize;
	PreshaderOut.Names = PreshaderIn.Names;
}

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_BINARY_OP_NONCOMM
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP



// --------------------------------------------------------------------------------------------------------------------------------------------------------
//
//	Print implementation.
//
// --------------------------------------------------------------------------------------------------------------------------------------------------------

struct FPrintContext
{
	FPrintContext(TConstArrayView<FPrintParameterInfo> InParameterInfos, TConstArrayView<FScriptName> InNames, bool bInPreFixup, TArray<FString>& OutInstructions)
		: ParameterInfos(InParameterInfos), Names(InNames), bPreFixup(bInPreFixup), Instructions(OutInstructions)
	{
		// Packed bool parameters use bit offsets, which are looked up separately in GetPackedParameterAtBit.
		uint16 MaxParameterOffset = 0;
		for (const FPrintParameterInfo& ParameterInfo : ParameterInfos)
		{
			if (!ParameterInfo.bPackedBool)
			{
				MaxParameterOffset = FMath::Max(MaxParameterOffset, (uint16)(ParameterInfo.Offset + ParameterInfo.ComponentCount * (ParameterInfo.bDouble ? 2 : 1)));
			}
		}

		ParameterLookup.SetNumUninitialized(MaxParameterOffset);
		FMemory::Memset(ParameterLookup.GetData(), 0xff, ParameterLookup.Num() * sizeof(uint16));

		for (int32 ParameterIndex = 0; ParameterIndex < ParameterInfos.Num(); ParameterIndex++)
		{
			const FPrintParameterInfo& ParameterInfo = ParameterInfos[ParameterIndex];
			if (ParameterInfo.bPackedBool)
			{
				continue;
			}

			int32 WordCount = ParameterInfo.ComponentCount * (ParameterInfo.bDouble ? 2 : 1);

			for (int32 WordIndex = 0; WordIndex < WordCount; WordIndex++)
			{
				ParameterLookup[ParameterInfo.Offset + WordIndex] = (uint16)ParameterIndex;
			}
		}
	}

	void MarkOffsetWritten(int32 Offset, int32 Dimension, bool bDouble)
	{
		if (bDouble)
		{
			Dimension *= 2;
		}
		for (int32 Index = 0; Index < Dimension; Index++)
		{
			if (Offset + Index < ParameterLookup.Num())
			{
				ParameterLookup[Offset + Index] = UINT16_MAX;
			}
		}
	}

	// OutComponentStart specifies the start component being fetched from the parameter
	const FScriptName GetParameterAtOffset(int32 Offset, int32& OutComponentStart)
	{
		if (Offset < ParameterLookup.Num() && ParameterLookup[Offset] != UINT16_MAX)
		{
			FPrintParameterInfo ParameterInfo = ParameterInfos[ParameterLookup[Offset]];
			OutComponentStart = ParameterInfo.bDouble ? (Offset - ParameterInfo.Offset) / 2 : Offset - ParameterInfo.Offset;
			return ParameterInfo.Name;
		}

		OutComponentStart = 0;
		return FScriptName();
	}

	FScriptName GetPackedParameterAtBit(int32 PackedBitOffset) const
	{
		for (const FPrintParameterInfo& ParameterInfo : ParameterInfos)
		{
			if (ParameterInfo.bPackedBool && PackedBitOffset >= ParameterInfo.Offset && PackedBitOffset < ParameterInfo.Offset + ParameterInfo.ComponentCount)
			{
				return ParameterInfo.Name;
			}
		}
		return FScriptName();
	}

	// Prints a packed bool location as its buffer word plus bit range, for example [5].y bits 3-4.
	void AppendPackedLocation(int32 PackedBitOffset, int32 Dimension, FString& InoutResult)
	{
		if (bPreFixup)
		{
			// Pre-fixup, the packed location is a register index.
			InoutResult.Appendf(TEXT("_%d"), PackedBitOffset);
			return;
		}

		int32 WordOffset = PackedBitOffset >> 5;
		int32 BitOffset = PackedBitOffset & 31;
		InoutResult.Appendf(TEXT("[%d]%s "), WordOffset / 4, GPreshader2LinearSwizzles[WordOffset % 4][1]);
		if (Dimension > 1)
		{
			InoutResult.Appendf(TEXT("bits %d-%d"), BitOffset, BitOffset + Dimension - 1);
		}
		else
		{
			InoutResult.Appendf(TEXT("bit %d"), BitOffset);
		}

		FScriptName ParameterName = GetPackedParameterAtBit(PackedBitOffset);
		if (!ParameterName.IsNone())
		{
			InoutResult.Append(TEXT(" \""));
			InoutResult.Append(*ParameterName.ToString());
			InoutResult.AppendChar(TEXT('\"'));
		}
	}

	void AppendUniformLocation(EPreshader2Type Type, int32 Dimension, int32 Offset, int32 ComponentStart, FString& InoutResult, FScriptName ParameterName = {})
	{
		if (bPreFixup)
		{
			// Pre-fixup, offsets are register indices, not offsets in the uniform buffer, so just print them as integers prefixed by underscore.
			InoutResult.Appendf(TEXT("_%d%s"), Offset, GPreshader2LinearSwizzles[ComponentStart][Dimension]);
		}
		else
		{
			// Note that the Preshader system supports locations that span float4 buffer elements, such as LWC which uses two float4 vectors.
			// Also, there's technically no alignment requirement for temporaries not accessed in the final buffer (the Preshader system sees
			// a flat array of words), and those need to print in some way (although for readability when debugging and simplicty of temporary
			// register allocation, we may choose not to use element spanning intermediates in practice).  We'll wrap to the next buffer
			// element and keep printing words that are being accessed in the current operation, for example [0].xyzw[1].xyzw or [0].w[1].xy.
			// It's not proper HLSL syntax, but it hopefully communicates the idea reasonably.
			int32 WordCount = Type == EPreshader2Type::Double || Type == EPreshader2Type::LWC ? Dimension * 2 : Dimension;
			bool bNeedComma = false;
			while (WordCount > 0)
			{
				if (bNeedComma)
				{
					InoutResult.Append(TEXT(", "));
				}
				bNeedComma = true;

				// Figure out how many words we need to print at the current offset
				int32 WordsToPrint = FMath::Min(4 - Offset % 4, WordCount);
				InoutResult.Appendf(TEXT("[%d]%s"), Offset / 4, GPreshader2LinearSwizzles[Offset % 4][WordsToPrint]);

				WordCount -= WordsToPrint;
				Offset += WordsToPrint;
			}
		}

		if (!ParameterName.IsNone())
		{
			InoutResult.Append(TEXT(" \""));
			InoutResult.Append(*ParameterName.ToString());
			InoutResult.AppendChar(TEXT('\"'));
		}
	}

	TConstArrayView<FPrintParameterInfo> ParameterInfos;

	// For each buffer location, holds what parameter was written there for quick lookup.  If something else overwrites
	// that offset, the values are cleared to UINT16_MAX.
	TArray<uint16> ParameterLookup;

	TConstArrayView<FScriptName> Names;

	bool bPreFixup;

	// Output list of instructions written to.
	TArray<FString>& Instructions;
};

static void UnaryPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type& Type, int32 Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	Dimension &= 0x7;

	int32 ComponentStart;
	FScriptName ParameterName = Context.GetParameterAtOffset(AOffset, ComponentStart);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Opcode == EPreshader2Opcode::Length ? 1 : Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	Context.AppendUniformLocation(Type, Dimension, AOffset, 0, Result, ParameterName);
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void BinaryPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	int32 AComponent;
	int32 BComponent;
	FScriptName AParameter = Context.GetParameterAtOffset(AOffset, AComponent);
	FScriptName BParameter = Context.GetParameterAtOffset(BOffset, BComponent);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Opcode == EPreshader2Opcode::Dot ? 1 : Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
	Result.Append(TEXT(", "));
	Context.AppendUniformLocation(Type, BInc ? Dimension : 1, BOffset, 0, Result, BParameter);
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void BinaryPrintConst(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, const uint8*& BData, int32 AInc, int32 BInc, int32 Swapped)
{
	// Copy data to an aligned buffer
	double BDataCopy[4];
	int32 CopyNum = BInc ? Dimension : 1;
	int32 CopySize = CopyNum * (Type == EPreshader2Type::Double ? 8 : 4);
	FMemory::Memcpy(BDataCopy, BData, CopySize);

	// Increment input pointer by copy size
	BData += CopySize;

	int32 AComponent;
	FScriptName AParameter = Context.GetParameterAtOffset(AOffset, AComponent);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];
	const TCHAR* ADimension = GPreshader2DimensionNames[AInc ? Dimension : 1];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);

	if (!Swapped)
	{
		// If swapped, we print "A" second below (and the constant goes first)
		Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
		Result.Append(TEXT(", { "));
	}
	else
	{
		Result.Append(TEXT("{ "));
	}

	int32 BNum = BInc ? Dimension : 1;
	for (int32 Index = 0; Index < BNum; Index++)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		switch (Type)
		{
		case EPreshader2Type::Float:    Result.Appendf(TEXT("%ff"), AsFloat(BDataCopy, 0, Index));  break;
		case EPreshader2Type::Integer:  Result.Appendf(TEXT("%d"), AsInt(BDataCopy, 0, Index));  break;
		case EPreshader2Type::Double:
		case EPreshader2Type::LWC:		Result.Appendf(TEXT("%lf"), AsDouble(BDataCopy, 0, Index));  break;
		}
	}

	if (Swapped)
	{
		Result.Append(TEXT(" }, "));
		Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
		Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);
	}
	else
	{
		Result.Appendf(TEXT(" })  %s%s"), TypeName, DimensionName);
	}

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

// Prints an op whose inputs are listed in Offsets / Incs, with InputTypes giving the type of each input.  Predicates print as Integer locations.
static void PredicatePrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type ResultType, int32 Dimension, int32 ResultOffset, TConstArrayView<int32> Offsets, TConstArrayView<int32> Incs, TConstArrayView<EPreshader2Type> InputTypes, const TCHAR* TypeSuffix)
{
	// Fetch parameter names before the result location is marked as written, as the result may overwrite an input.
	TArray<FScriptName, TFixedAllocator<3>> Parameters;
	for (int32 InputIndex = 0; InputIndex < Offsets.Num(); InputIndex++)
	{
		int32 ComponentStart;
		Parameters.Add(Context.GetParameterAtOffset(Offsets[InputIndex], ComponentStart));
	}

	FString Result;
	Context.AppendUniformLocation(ResultType, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	for (int32 InputIndex = 0; InputIndex < Offsets.Num(); InputIndex++)
	{
		if (InputIndex)
		{
			Result.Append(TEXT(", "));
		}
		Context.AppendUniformLocation(InputTypes[InputIndex], Incs[InputIndex] ? Dimension : 1, Offsets[InputIndex], 0, Result, Parameters[InputIndex]);
	}
	Result.Appendf(TEXT(")  %s"), TypeSuffix);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, ResultType == EPreshader2Type::Double);
}

static void LogicalPrint(FPrintContext& Context, EPreshader2Opcode Opcode, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc, bool bUnary)
{
	const EPreshader2Type InputTypes[] = { EPreshader2Type::Integer, EPreshader2Type::Integer };
	const int32 Offsets[] = { AOffset, BOffset };
	const int32 Incs[] = { AInc, BInc };
	const int32 NumInputs = bUnary ? 1 : 2;

	FString TypeSuffix = FString::Printf(TEXT("bool%s"), GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, EPreshader2Type::Integer, Dimension, ResultOffset, MakeArrayView(Offsets, NumInputs), MakeArrayView(Incs, NumInputs), MakeArrayView(InputTypes, NumInputs), *TypeSuffix);
}

static void ComparePrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	const EPreshader2Type InputTypes[] = { Type, Type };
	const int32 Offsets[] = { AOffset, BOffset };
	const int32 Incs[] = { AInc, BInc };

	FString TypeSuffix = FString::Printf(TEXT("%s%s -> bool%s"), GPreshader2TypeNames[(int32)Type], GPreshader2DimensionNames[Dimension], GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, EPreshader2Type::Integer, Dimension, ResultOffset, MakeArrayView(Offsets), MakeArrayView(Incs), MakeArrayView(InputTypes), *TypeSuffix);
}

static void SelectPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 ConditionOffset, int32 AOffset, int32 BOffset, int32 ConditionInc, int32 AInc, int32 BInc)
{
	const EPreshader2Type InputTypes[] = { EPreshader2Type::Integer, Type, Type };
	const int32 Offsets[] = { ConditionOffset, AOffset, BOffset };
	const int32 Incs[] = { ConditionInc, AInc, BInc };

	FString TypeSuffix = FString::Printf(TEXT("%s%s"), GPreshader2TypeNames[(int32)Type], GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, Type, Dimension, ResultOffset, MakeArrayView(Offsets), MakeArrayView(Incs), MakeArrayView(InputTypes), *TypeSuffix);
}

void OpPrint(const FOpUnpackBool&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), PackedBitOffset(2), Dimension(1)
	ResultOffset = FetchOffset(OpcodePtr);
	int32 PackedBitOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = UnpackBool("));
	Context.AppendPackedLocation(PackedBitOffset, Dimension, Result);
	Result.Appendf(TEXT(")  bool%s"), GPreshader2DimensionNames[Dimension]);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, false);
}

void OpPrint(const FOpPackBool&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), PackedBitOffset(2), SourceOffset(2), Dimension(1)
	int32 PackedBitOffset = FetchOffset(OpcodePtr);
	int32 SourceOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	ResultOffset = INDEX_NONE;
	OpcodePtr += 5;

	FString Result;
	Context.AppendPackedLocation(PackedBitOffset, Dimension, Result);
	Result.Append(TEXT(" = PackBool("));
	Context.AppendUniformLocation(Type, Dimension, SourceOffset, 0, Result);
	Result.Appendf(TEXT(")  bool%s"), GPreshader2DimensionNames[Dimension]);

	Context.Instructions.Add(Result);
}

void OpPrint(const FOpMove&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	uint8 CountData = OpcodePtr[0];
	ResultOffset = FetchOffset(OpcodePtr + 1);
	OpcodePtr += 3;

	// MoveNum and MoveSizes here are all one less than their actual count
	uint8 MoveNum = (CountData & 0x3);
	uint8 MoveSizes[4] =
	{
		((CountData >> 2) & 0x3),			// 2 bit first move size
		((CountData >> 4) & 0x3),			// 2 bit second move size
		((ResultOffset >> 15) & 0x1),		// 1 bit third move size
		0									// 0 bit implicit fourth move size
	};
	Type = (EPreshader2Type)(CountData >> 6);
	ResultOffset &= 0x7fff;

	// Compute dimension first, rather than in loop below, so we can print it.
	Dimension = 0;
	for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex)
	{
		Dimension += MoveSizes[MoveIndex] + 1;
	}

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[MoveNum + 1];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = Move("));

	bool bFirstElement = true;
	for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex, OpcodePtr += 2)
	{
		int32 SourceOffset = FetchOffset(OpcodePtr);

		for (int32 MoveWord = 0; MoveWord <= MoveSizes[MoveIndex]; ++MoveWord)
		{
			if (!bFirstElement)
			{
				Result.Append(TEXT(", "));
			}
			bFirstElement = false;

			Context.AppendUniformLocation(Type, ElementSizeInWords, SourceOffset + MoveWord * ElementSizeInWords, 0, Result);
		}
	}
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void OpPrint(const FOpMoveForFixup&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	Dimension = OpcodePtr[0];
	ResultOffset = FetchOffset(OpcodePtr + 1);
	uint8 ComponentStart = OpcodePtr[3];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;
	OpcodePtr += 4;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	TArray<uint16, TFixedAllocator<4>> SourceOffsets;
	SourceOffsets.SetNumUninitialized(Dimension);
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr += 2)
	{
		SourceOffsets[RegisterIndex] = FetchOffset(OpcodePtr);
	}
	TConstArrayView<uint8> SourceRegisters(OpcodePtr, Dimension);
	OpcodePtr += Dimension;

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, ComponentStart, Result);
	Result.Append(TEXT(" = MoveForFixup("));

	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		Result.Appendf(TEXT("_%d%s"), (int32)SourceOffsets[Index], GPreshader2LinearSwizzles[SourceRegisters[Index]][1]);
	}
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void OpPrint(const FOpConstant&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)
	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	// Copy data to an aligned buffer
	double DataCopy[4];
	const uint8* DataPtr = OpcodePtr + 3;
	int32 ElementSize = Type == EPreshader2Type::Double ? 8 : 4;
	int32 CopySize = Dimension * ElementSize;
	FMemory::Memcpy(DataCopy, DataPtr, CopySize);

	OpcodePtr = DataPtr + CopySize;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = Constant({ "));

	for (int32 Index = 0; Index < Dimension; Index++)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		switch (Type)
		{
		case EPreshader2Type::Float:    Result.Appendf(TEXT("%ff"), AsFloat(DataCopy, 0, Index));  break;
		case EPreshader2Type::Integer:  Result.Appendf(TEXT("%d"), AsInt(DataCopy, 0, Index));  break;
		case EPreshader2Type::Double:
		case EPreshader2Type::LWC:		Result.Appendf(TEXT("%lf"), AsDouble(DataCopy, 0, Index));  break;
		}
	}
	Result.Appendf(TEXT(" })  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void OpPrint(const FOpRuntimeVirtualTextureUniform&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	// Parameter info.
	FHashedMaterialParameterInfo ParameterInfo;
	OpcodePtr = FetchHashedMaterialParameterInfo(Context.Names, OpcodePtr + 3, ParameterInfo);

	// Other data.
	int32 TextureIndex;
	int32 VectorIndex;
	FetchDataValue(OpcodePtr, TextureIndex);
	FetchDataValue(OpcodePtr, VectorIndex);

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = RuntimeVirtualTexture(\"%s\", %d, %d)  %s%d"), *ParameterInfo.GetName().ToString(), TextureIndex, VectorIndex, GPreshader2TypeNames[(int32)Type], (int32)Dimension);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, 8, false);
}

void PrintTextureOp(FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	// Parameter info.
	FHashedMaterialParameterInfo ParameterInfo;
	OpcodePtr = FetchHashedMaterialParameterInfo(Context.Names, OpcodePtr + 3, ParameterInfo);

	// Other data.
	int32 TextureIndex;
	FetchDataValue(OpcodePtr, TextureIndex);

	// Set output type to float
	Type = EPreshader2Type::Float;

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s(\"%s\", %d)  %s%d"), GPreshader2OpcodeNames[(int32)Opcode], *ParameterInfo.GetName().ToString(), TextureIndex, GPreshader2TypeNames[(int32)Type], (int32)Dimension);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, false);
}

void OpPrint(const FOpTexelSize&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	PrintTextureOp(Context, Opcode, OpcodePtr, Type, Dimension, ResultOffset);
}

void OpPrint(const FOpTextureSize&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	PrintTextureOp(Context, Opcode, OpcodePtr, Type, Dimension, ResultOffset);
}

void OpPrint(const FOpExternalTextureCoordinateScaleRotation&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpPrint(const FOpExternalTextureCoordinateOffset&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }
void OpPrint(const FOpSparseVolumeTextureUniform&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset) { checkNoEntry(); }


// Cut-and-paste from Evaluate, with print functions substituted -- see comments on the original macros for details.
#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																																	\
		OpcodePtr += 2;									/* Skip to AOffset */																							\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */												\
		ResultOffset = FetchOffset(ResultSrc);																															\
		AOffset = FetchOffset(OpcodePtr);																																\
		Dimension = OpcodePtr[2];						/* Dimension value which may include extra payload */															\
		Type = (EPreshader2Type)(Dimension >> 6);																														\
		OpcodePtr += 3;																																					\
	case EPreshader2Opcode::OP_NAME ## _Reuse:																															\
		UnaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset);																							\
		Dimension = Dimension & 7;						/* Dimension that's preserved across loop iterations, with payload removed */									\
		break;

#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) \
	case EPreshader2Opcode::OP_NAME: [[fallthrough]];

#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																												\
		UnaryPrint(Context, Opcode, Type, Dimension | (((uint8)Opcode - (uint8)EPreshader2Opcode::Cast_Reuse) << 4), ResultOffset, AOffset);		\
		break;

#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																			\
		ResultOffset = FetchOffset(OpcodePtr);																	\
		AOffset = FetchOffset(OpcodePtr + 2);																	\
		Dimension = OpcodePtr[4];																				\
		OpcodePtr += 5;																							\
		Type = (EPreshader2Type)(Dimension >> 6);																\
		UnaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset);									\
		break;

#define PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, SWAPPED_VAR) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		BinaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstReuse:																			\
		AInc = 1;																											\
		BInc = 1;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstReuseScalar:																	\
		AInc = 1;																											\
		BInc = 0;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _Const:																				\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _ConstInPlace:	/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		{ SWAPPED_VAR = (Dimension >> 3) & 1; }																				\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER) \
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, int32 SwappedIgnore)												\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryPrintConst(Context, Opcode, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, 0);				\
		break;

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER) \
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, Swapped)															\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryPrintConst(Context, Opcode, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, Swapped);			\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuse:																		\
		AInc = 1;																											\
		BInc = 1;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuseScalar:																\
		AInc = 1;																											\
		BInc = 0;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;

#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = FetchOffset(OpcodePtr);																				\
		AOffset = FetchOffset(OpcodePtr + 2);																				\
		BOffset = FetchOffset(OpcodePtr + 4);																				\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		BinaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		break;

#define PRESHADER2_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		OpPrint(FOp ## OP_NAME(), Context, Opcode, OpcodePtr, Type, Dimension, ResultOffset);								\
		break;

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\
	OP_NAME ## _Evaluate:																									\
		LogicalPrint(Context, Opcode, Dimension, ResultOffset, AOffset, 0, AInc, 0, true);									\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		LogicalPrint(Context, Opcode, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc, false);						\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_COMPARE_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		ComparePrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_SELECT_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		ConditionOffset = FetchOffset(OpcodePtr);																			\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		OpcodePtr += 4;									/* Skip over ConditionOffset and BOffset */							\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		ConditionOffset = FetchOffset(OpcodePtr + 2);																		\
		BOffset = FetchOffset(OpcodePtr + 4);																				\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
	OP_NAME ## _Evaluate:																									\
		ConditionInc = (ConditionOffset >> 15) & 1;																			\
		ConditionOffset &= 0x7fff;																							\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		SelectPrint(Context, Opcode, Type, Dimension, ResultOffset, ConditionOffset, AOffset, BOffset, ConditionInc, AInc, BInc);	\
		break;


void Print(const UE::Shader::FPreshaderData& Preshader, TConstArrayView<FPrintParameterInfo> ParameterMap, TArray<FString>& OutInstructions)
{
	FPrintContext Context(ParameterMap, Preshader.Names, Preshader.bPreFixup, OutInstructions);

	// Remaining code in this function verbatim copied from Evaluate (although macro definitions are different).
	const uint8* OpcodePtr = Preshader.Data.GetData();
	const uint8* OpcodeEnd = OpcodePtr + Preshader.Data.Num();

	// Variables that are preserved between loop iterations, for "Reuse" opcode variants
	EPreshader2Type Type = EPreshader2Type::Float;
	int32 Dimension = 0;
	int32 ResultOffset = 0;

	while (OpcodePtr < OpcodeEnd)
	{
		const EPreshader2Opcode Opcode = (EPreshader2Opcode)*OpcodePtr;
		OpcodePtr++;

		// When an operation is set to "reuse", the result offset from the previous loop iteration is used as both input and output.
		// Initialize these to the same, in case we hit that code path.
		int32 AOffset = ResultOffset;

		// When an operation is set to "in place", the result and first argument will both be fetched from the same address.
		// Store a copy of the original address before it gets advanced, in case we hit that code path.  These two statements
		// outside the switch statement avoid the need for extra branches for every switch case where fallthrough is used,
		// reducing code size.
		const uint8* ResultSrc = OpcodePtr;

		// Temporaries, to reduce clutter in the case statement macros
		int32 BOffset;
		int32 AInc;
		int32 BInc;
		int32 Swapped;
		int32 ConditionOffset;
		int32 ConditionInc;

		switch (Opcode)
		{
			#include "Shader/Preshader2Opcodes.inl"
		}
	}
}

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP



// --------------------------------------------------------------------------------------------------------------------------------------------------------
//
//	Unit tests
//
// --------------------------------------------------------------------------------------------------------------------------------------------------------
struct FUnitTestValue
{
	FVector4f Float;
	FVector4 Double;
	int32 Integer[4];
	float LWC[8];			// Tile / Offset pairs

	void* GetData(EPreshader2Type Type)
	{
		switch (Type)
		{
		case EPreshader2Type::Float:  return &Float;
		case EPreshader2Type::Double:  return &Double;
		case EPreshader2Type::Integer:  return &Integer[0];
		default:  return &LWC[0];
		}
	}

	const void* GetData(EPreshader2Type Type) const
	{
		return const_cast<FUnitTestValue*>(this)->GetData(Type);
	}

	static int32 GetElementSize(EPreshader2Type Type)
	{
		return ((Type == EPreshader2Type::Double) || (Type == EPreshader2Type::LWC)) ? 8 : 4;
	}

	// Initialize LWC data from the double version of the data
	void InitLWCData()
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			FLargeWorldRenderScalar LWCValue(Double[Index]);

			LWC[Index*2 + 0] = LWCValue.GetTile();
			LWC[Index*2 + 1] = LWCValue.GetOffset();
		}
	}
};

struct FUnitTestContext
{
	const uint8 UnusedByte = 0xeb;

	EPreshader2Opcode Op;

	TStaticArray<float, 32> ResultsBuffer;
	UE::Shader::FPreshaderData PreshaderData;
	uint32 UnusedMemoryPattern[8];

	FUnitTestContext(EPreshader2Opcode InOp)
		: Op(InOp)
	{
		FMemory::Memset(UnusedMemoryPattern, UnusedByte);
		FMemory::Memset(ResultsBuffer, UnusedByte);
	}

	void SetInput(uint16 Offset, EPreshader2Type Type, int32 InputDimension, const FUnitTestValue& Input)
	{
		FMemory::Memcpy(&ResultsBuffer[Offset], Input.GetData(Type), InputDimension * FUnitTestValue::GetElementSize(Type));
	}

	void EvaluateTest(FUnitTestValue& ExpectedOutput, EPreshader2Type Type, int32 InputDimension, int32 OutputDimension = INDEX_NONE, bool bCheckUnused = true)
	{
		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, ResultsBuffer);

		// If output dimension is not set, it is assumed to equal the input dimension
		OutputDimension = (OutputDimension == INDEX_NONE) ? InputDimension : OutputDimension;

		uint32 DataSize = OutputDimension * FUnitTestValue::GetElementSize(Type);

		Evaluate(DataContext);

		checkf(FMemory::Memcmp(ResultsBuffer.GetData(), ExpectedOutput.GetData(Type), DataSize) == 0, TEXT("Unit Test Fail:  %s  %d  %d"), GPreshader2OpcodeNames[(int32)Op], (int32)Type, InputDimension);

		// In-place ops that write to smaller types may not be able to unit test for unused bytes after the expected output.  In that case, we'll skip the test.
		if (bCheckUnused)
		{
			checkf(FMemory::Memcmp((uint8*)ResultsBuffer.GetData() + DataSize, UnusedMemoryPattern, 32 - DataSize) == 0, TEXT("Unit Test Failed:  %s  %d  %d"), GPreshader2OpcodeNames[(int32)Op], (int32)Type, InputDimension);
		}

		// After a successful test, reset the buffer to unused and the opcode array.
		FMemory::Memset(ResultsBuffer, UnusedByte);
		PreshaderData.Data.Empty();
	}
};

static void UnitTestUnaryOp(EPreshader2Opcode Op, FUnitTestValue& Input, FUnitTestValue& ExpectedOutput)
{
	FUnitTestContext Context(Op);
	int32 TypesToTest = Op < EPreshader2Opcode::UnaryNoInt ? 3 : 2;

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		for (int32 TypeIndex = 0; TypeIndex < TypesToTest; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;
			uint32 DataSize = Dimension * FUnitTestValue::GetElementSize(Type);

			// Test of separate source and destination offset (data starts at offset 8, result written to offset 0)
			EmitUnaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 8, false);

			Context.SetInput(8, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Test of in-place result offset (data starts at offset 0, result written to offset 0)
			EmitUnaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, false);

			Context.SetInput(0, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Test of reused result offset (previous op writes a constant of the given type to offset 0, then that value is used as the input AND result of the next op)
			EmitConstantOp(Context.PreshaderData, Type, Dimension, 0, Input.GetData(Type));
			EmitUnaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, true);

			Context.EvaluateTest(ExpectedOutput, Type, Dimension);
		}
	}
}

static void UnitTestBinaryOp(EPreshader2Opcode Op, FUnitTestValue& InputA, FUnitTestValue& InputB, bool bScalarA, bool bScalarB, FUnitTestValue& ExpectedOutput)
{
	FUnitTestContext Context(Op);
	int32 TypesToTest = Op < EPreshader2Opcode::BinaryNoInt ? 3 : 2;

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		for (int32 TypeIndex = 0; TypeIndex < TypesToTest; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;
			uint32 DataSize = Dimension * FUnitTestValue::GetElementSize(Type);

			// Test of separate source and destination offset (data starts at offset 8 and 16, result written to offset 0)
			EmitBinaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 8, 16, bScalarA, bScalarB);

			Context.SetInput(8, Type, bScalarA ? 1 : Dimension, InputA);
			Context.SetInput(16, Type, bScalarB ? 1 : Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Test of in-place result offset (data starts at offset 0 and 16, result written to offset 0)
			EmitBinaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, 16, bScalarA, bScalarB);

			Context.SetInput(0, Type, bScalarA ? 1 : Dimension, InputA);
			Context.SetInput(16, Type, bScalarB ? 1 : Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Reuse result doesn't work if first argument is scalar
			if (bScalarA == false)
			{
				// Test of reused result offset (previous op writes a constant of the given type to offset 0, then that value is used as the input AND result of the next op)
				EmitConstantOp(Context.PreshaderData, Type, bScalarA ? 1 : Dimension, 0, InputA.GetData(Type));
				EmitBinaryOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, 16, bScalarA, bScalarB, true);

				Context.SetInput(16, Type, bScalarB ? 1 : Dimension, InputB);
				Context.EvaluateTest(ExpectedOutput, Type, Dimension);
			}

			//-------------------------------------------------------------------------------------------------------------
			// Same tests repeated with immediate constant for second op
			//-------------------------------------------------------------------------------------------------------------
			EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 8, InputB.GetData(Type), bScalarA, bScalarB);

			Context.SetInput(8, Type, bScalarA ? 1 : Dimension, InputA);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Test of in-place result offset (data starts at offset 0, result written to offset 0)
			EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, InputB.GetData(Type), bScalarA, bScalarB);

			Context.SetInput(0, Type, bScalarA ? 1 : Dimension, InputA);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Reuse result doesn't work if first argument is scalar
			if (bScalarA == false)
			{
				// Test of reused result offset (previous op writes a constant of the given type to offset 0, then that value is used as the input AND result of the next op)
				EmitConstantOp(Context.PreshaderData, Type, bScalarA ? 1 : Dimension, 0, InputA.GetData(Type));
				EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, InputB.GetData(Type), bScalarA, bScalarB, true);

				Context.EvaluateTest(ExpectedOutput, Type, Dimension);
			}

			//-------------------------------------------------------------------------------------------------------------
			// Same tests repeated with immediate constant for first op (swapped, constant data from A)
			//-------------------------------------------------------------------------------------------------------------
			EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 8, InputA.GetData(Type), bScalarB, bScalarA, false, /*bSwapped=*/ true);

			Context.SetInput(8, Type, bScalarB ? 1 : Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Test of in-place result offset (data starts at offset 0, result written to offset 0)
			EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, InputA.GetData(Type), bScalarB, bScalarA, false, /*bSwapped=*/ true);

			Context.SetInput(0, Type, bScalarB ? 1 : Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension);

			// Reuse result doesn't work if second argument is scalar
			if (bScalarB == false)
			{
				// Test of reused result offset (previous op writes a constant of the given type to offset 0, then that value is used as the input AND result of the next op)
				EmitConstantOp(Context.PreshaderData, Type, bScalarB ? 1 : Dimension, 0, InputB.GetData(Type));
				EmitBinaryConstOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, InputA.GetData(Type), bScalarB, bScalarA, true, /*bSwapped=*/ true);

				Context.EvaluateTest(ExpectedOutput, Type, Dimension);
			}
		}
	}
}

static void UnitTestCast()
{
	FUnitTestContext Context(EPreshader2Opcode::Cast);
	FUnitTestValue Input
	{
		FVector4f(10000000, 10, 100, 1000),
		FVector4(10000000, 10, 100, 1000),
		{ 10000000, 10, 100, 1000 },
	};
	Input.InitLWCData();

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		for (int32 DestTypeIndex = 0; DestTypeIndex <= (int32)EPreshader2Type::LWC; ++DestTypeIndex)
		{
			EPreshader2Type DestType = (EPreshader2Type)DestTypeIndex;
			int32 DestDataSize = Dimension * (DestType == EPreshader2Type::LWC ? 8 : FUnitTestValue::GetElementSize(DestType));

			for (int32 SrcTypeIndex = 0; SrcTypeIndex <= (int32)EPreshader2Type::Integer; ++SrcTypeIndex)
			{
				EPreshader2Type SrcType = (EPreshader2Type)SrcTypeIndex;

				// Casts to the same type aren't valid.
				if (SrcType == DestType)
				{
					continue;
				}

				EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Cast, SrcType, Dimension, 0, 8, false, DestType);

				Context.SetInput(8, SrcType, Dimension, Input);
				Context.EvaluateTest(Input, DestType, Dimension);

				// Test of in-place result offset (data starts at offset 0, result written to offset 0)
				EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Cast, SrcType, Dimension, 0, 0, false, DestType);

				// In place conversion to smaller type won't leave unused pattern in remaining bytes, so only do unused test if dest type isn't larger than source type.
				bool bCheckUnused = FUnitTestValue::GetElementSize(SrcType) <= FUnitTestValue::GetElementSize(DestType);
				Context.SetInput(0, SrcType, Dimension, Input);
				Context.EvaluateTest(Input, DestType, Dimension, Dimension, bCheckUnused);

				// Test of reused result offset (previous op writes a constant of the given type to offset 0, then that value is used as the input AND result of the next op)
				EmitConstantOp(Context.PreshaderData, SrcType, Dimension, 0, Input.GetData(SrcType));
				EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Cast, SrcType, Dimension, 0, 0, true, DestType);

				Context.EvaluateTest(Input, DestType, Dimension, Dimension, bCheckUnused);
			}
		}
	}
}

static void UnitTestLength()
{
	FUnitTestContext Context(EPreshader2Opcode::Length);
	FUnitTestValue Input
	{
		FVector4f(10, 20, 30, 40),
		FVector4(10, 20, 30, 40),
	};
	FUnitTestValue ExpectedResult;

	// Output of length is a scalar.
	const int32 OutputDimension = 1;

	for (int32 Dimension = 2; Dimension <= 4; ++Dimension)
	{
		switch (Dimension)
		{
		case 2:
			ExpectedResult.Float[0] = FVector2f(Input.Float).Length();
			ExpectedResult.Double[0] = FVector2d(Input.Double).Length();
			break;
		case 3:
			ExpectedResult.Float[0] = FVector3f(Input.Float).Length();
			ExpectedResult.Double[0] = FVector3d(Input.Double).Length();
			break;
		case 4:
			ExpectedResult.Float[0] = FMath::Sqrt(Dot4(Input.Float, Input.Float));
			ExpectedResult.Double[0] = FMath::Sqrt(Dot4(Input.Double, Input.Double));
			break;
		}

		for (int32 TypeIndex = 0; TypeIndex <= 1; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;

			EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Length, Type, Dimension, 0, 8, false);

			Context.SetInput(8, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedResult, Type, Dimension, OutputDimension);

			// Test of in-place result offset (data starts at offset 0, result written to offset 0)
			EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Length, Type, Dimension, 0, 0, false);

			Context.SetInput(0, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedResult, Type, Dimension, OutputDimension, /*bCheckUnused=*/ false);		// Output type is smaller, don't check unused bytes
		}
	}
}

static void UnitTestNormalize()
{
	FUnitTestContext Context(EPreshader2Opcode::Normalize);
	FUnitTestValue Input
	{
		FVector4f(10, 20, 30, 40),
		FVector4(10, 20, 30, 40),
	};

	// Normalize downcasts to float automatically, so output type is always float
	const EPreshader2Type OutputType = EPreshader2Type::Float;

	for (int32 Dimension = 2; Dimension <= 4; ++Dimension)
	{
		for (int32 TypeIndex = 0; TypeIndex <= 1; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;

			// Generate output
			FUnitTestValue ExpectedOutput;
			if (Type == EPreshader2Type::Float)
			{
				switch (Dimension)
				{
				case 2:
					{
						FVector2f Input2(Input.Float);
						Input2.Normalize();
						ExpectedOutput.Float = FVector4f(Input2, FVector2f{});
						break;
					}
				case 3:
					{
						FVector3f Input3(Input.Float);
						Input3.Normalize();
						ExpectedOutput.Float = FVector4f(Input3, 0.0f);
						break;
					}
				default:
					{
						// No normalize implementation on vector4?  Use the quaternion version.
						FQuat4f TempQuat = FQuat4f(Input.Float.X, Input.Float.Y, Input.Float.Z, Input.Float.W);
						TempQuat.Normalize();
						ExpectedOutput.Float = FVector4f(TempQuat.X, TempQuat.Y, TempQuat.Z, TempQuat.W);
						break;
					}
				}
			}
			else
			{
				// Calculation is done with doubles, then downcasted
				switch (Dimension)
				{
				case 2:
					{
						FVector2d Input2(Input.Double);
						Input2.Normalize();
						ExpectedOutput.Float = FVector4f(FVector4(Input2, FVector2d{}));
						break;
					}
				case 3:
					{
						FVector3d Input3(Input.Double);
						Input3.Normalize();
						ExpectedOutput.Float = FVector4f(FVector4(Input3, 0.0));
						break;
					}
				default:
					{
						// No normalize implementation on vector4?  Use the quaternion version.
						FQuat4d TempQuat = FQuat4d(Input.Double.X, Input.Double.Y, Input.Double.Z, Input.Double.W);
						TempQuat.Normalize();
						ExpectedOutput.Float = FVector4f(FVector4(TempQuat.X, TempQuat.Y, TempQuat.Z, TempQuat.W));
						break;
					}
				}
			}

			// Test of separate source and destination offset (data starts at offset 8, result written to offset 0)
			EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Normalize, Type, Dimension, 0, 8, false);

			Context.SetInput(8, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedOutput, OutputType, Dimension);

			// Test of in-place result offset (data starts at offset 0, result written to offset 0)
			EmitUnaryOp(Context.PreshaderData, EPreshader2Opcode::Normalize, Type, Dimension, 0, 0, false);

			Context.SetInput(0, Type, Dimension, Input);
			Context.EvaluateTest(ExpectedOutput, OutputType, Dimension, Dimension, /*bCheckUnused=*/ Type == OutputType);
		}
	}
}

static void UnitTestCross(FUnitTestValue& InputA, FUnitTestValue& InputB)
{
	FUnitTestContext Context(EPreshader2Opcode::Cross);
	FUnitTestValue ExpectedOutput;
	ExpectedOutput.Float = InputA.Float ^ InputB.Float;
	ExpectedOutput.Double = InputA.Double ^ InputB.Double;

	for (int32 TypeIndex = 0; TypeIndex < 2; ++TypeIndex)
	{
		// Cross only operates on 3 component vectors
		const int32 Dimension = 3;
		EPreshader2Type Type = (EPreshader2Type)TypeIndex;

		// Test of separate source and destination offset (data starts at offset 8 and 16, result written to offset 0)
		EmitBinaryOp(Context.PreshaderData, EPreshader2Opcode::Cross, Type, Dimension, 0, 8, 16, false, false);

		Context.SetInput(8, Type, Dimension, InputA);
		Context.SetInput(16, Type, Dimension, InputB);
		Context.EvaluateTest(ExpectedOutput, Type, Dimension);

		// Test of in-place result offset (data starts at offset 0 and 16, result written to offset 0)
		EmitBinaryOp(Context.PreshaderData, EPreshader2Opcode::Cross, Type, Dimension, 0, 0, 16, false, false);

		Context.SetInput(0, Type, Dimension, InputA);
		Context.SetInput(16, Type, Dimension, InputB);
		Context.EvaluateTest(ExpectedOutput, Type, Dimension);
	}
}

static void UnitTestDot(FUnitTestValue& InputA, FUnitTestValue& InputB)
{
	FUnitTestContext Context(EPreshader2Opcode::Dot);

	// Output of dot is a scalar.
	const int32 OutputDimension = 1;

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		FUnitTestValue ExpectedOutput;
		switch (Dimension)
		{
		case 1:
			ExpectedOutput.Float = FVector4f(InputA.Float[0] * InputB.Float[0]);
			ExpectedOutput.Double = FVector4(InputA.Double[0] * InputB.Double[0]);
			break;
		case 2:
			ExpectedOutput.Float = FVector4f(InputA.Float[0] * InputB.Float[0] + InputA.Float[1] * InputB.Float[1]);
			ExpectedOutput.Double = FVector4(InputA.Double[0] * InputB.Double[0] + InputA.Double[1] * InputB.Double[1]);
			break;
		case 3:
			ExpectedOutput.Float = FVector4f(Dot3(InputA.Float, InputB.Float));
			ExpectedOutput.Double = FVector4(Dot3(InputA.Double, InputB.Double));
			break;
		default:
			ExpectedOutput.Float = FVector4f(Dot4(InputA.Float, InputB.Float));
			ExpectedOutput.Double = FVector4(Dot4(InputA.Double, InputB.Double));
			break;
		}

		for (int32 TypeIndex = 0; TypeIndex < 2; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;

			// Test of separate source and destination offset (data starts at offset 8 and 16, result written to offset 0)
			EmitBinaryOp(Context.PreshaderData, EPreshader2Opcode::Dot, Type, Dimension, 0, 8, 16, false, false);

			Context.SetInput(8, Type, Dimension, InputA);
			Context.SetInput(16, Type, Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension, OutputDimension);

			// Test of in-place result offset (data starts at offset 0 and 16, result written to offset 0)
			EmitBinaryOp(Context.PreshaderData, EPreshader2Opcode::Dot, Type, Dimension, 0, 0, 16, false, false);

			Context.SetInput(0, Type, Dimension, InputA);
			Context.SetInput(16, Type, Dimension, InputB);
			Context.EvaluateTest(ExpectedOutput, Type, Dimension, OutputDimension, /*bCheckUnused=*/ false);
		}
	}
}

// Move doesn't use FUnitTestContext, as it requires custom input initialization and validation.
static void UnitTestMove(TConstArrayView<uint16> Pattern)
{
	int32 Dimension = Pattern.Num();

	TStaticArray<float, 32> ResultsBuffer;
	UE::Shader::FPreshaderData PreshaderData;

	const uint8 UnusedByte = 0xeb;
	uint64 UnusedMemoryPattern;
	FMemory::Memset(UnusedMemoryPattern, UnusedByte);

	int32 DataSize;
	FUnitTestValue ExpectedOutput;
	FMemory::Memset(ExpectedOutput, UnusedByte);

	EPreshader2Type Type = EPreshader2Type::Float;

	FMemory::Memset(ResultsBuffer, UnusedByte);

	// Write the value in the pattern as float at the given offset.  This will produce an output equal to the input pattern
	// if the correct words are moved.
	for (int32 Index = 0; Index < Pattern.Num(); ++Index)
	{
		AsFloat(ResultsBuffer.GetData(), Pattern[Index], 0) = Pattern[Index];
		ExpectedOutput.Float[Index] = Pattern[Index];
	}

	{
		PreshaderData.Data.Empty();
		EmitMoveOp(PreshaderData, Type, 0, Pattern);

		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, ResultsBuffer);
		Evaluate(DataContext);

		DataSize = Pattern.Num() * FUnitTestValue::GetElementSize(Type);
		check(FMemory::Memcmp(ResultsBuffer.GetData(), ExpectedOutput.GetData(Type), DataSize) == 0);

		// Check that memory after the destination of the move wasn't touched
		for (uint16 Index = Pattern.Num(); Index < 8; ++Index)
		{
			if (Pattern.Contains(Index))
			{
				// Memory was source data from the pattern, make sure it still has a value equal to its offset
				check(AsFloat(ResultsBuffer.GetData(), Index, 0) == (float)Index);
			}
			else
			{
				// Memory should be unused
				check(FMemory::Memcmp(&ResultsBuffer[Index], &UnusedMemoryPattern, sizeof(float)) == 0);
			}
		}
	}

	{
		// Repeat test for double format.  We'll double the offsets in the pattern since double format requires even offsets.
		TArray<uint16> PatternDouble;
		for (uint16 PatternOffset : Pattern)
		{
			PatternDouble.Add(PatternOffset * 2);
		}

		Type = EPreshader2Type::Double;

		FMemory::Memset(ResultsBuffer, UnusedByte);

		for (int32 Index = 0; Index < PatternDouble.Num(); ++Index)
		{
			AsDouble(ResultsBuffer.GetData(), PatternDouble[Index], 0) = PatternDouble[Index];
			ExpectedOutput.Double[Index] = PatternDouble[Index];
		}

		PreshaderData.Data.Empty();
		EmitMoveOp(PreshaderData, Type, 0, PatternDouble);

		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, ResultsBuffer);
		Evaluate(DataContext);

		DataSize = PatternDouble.Num() * FUnitTestValue::GetElementSize(Type);
		check(FMemory::Memcmp(ResultsBuffer.GetData(), ExpectedOutput.GetData(Type), DataSize) == 0);

		// Check that memory after the destination of the move wasn't touched.  Check doubles at every other offset.
		for (uint16 Index = PatternDouble.Num() * 2; Index < 16; Index += 2)
		{
			if (PatternDouble.Contains(Index))
			{
				// Memory was source data from the pattern, make sure it still has a value equal to its offset
				check(AsDouble(ResultsBuffer.GetData(), Index, 0) == (double)Index);
			}
			else
			{
				// Memory should be unused
				check(FMemory::Memcmp(&ResultsBuffer[Index], &UnusedMemoryPattern, sizeof(double)) == 0);
			}
		}
	}
}

#define UNIT_TEST_UNARY(X,Y,Z,W,OP,FUNC) do {												\
	FUnitTestValue Input { FVector4f(X, Y, Z, W), FVector4(X, Y, Z, W), { X, Y, Z, W } };	\
	FUnitTestValue ExpectedOutput{															\
		FVector4f(FUNC((float)X), FUNC((float)Y), FUNC((float)Z), FUNC((float)W)),			\
		FVector4(FUNC((double)X), FUNC((double)Y), FUNC((double)Z), FUNC((double)W)),		\
		{ FUNC((int32)X), FUNC((int32)Y), FUNC((int32)Z), FUNC((int32)W) } };				\
	UnitTestUnaryOp(EPreshader2Opcode::OP, Input, ExpectedOutput); } while(0)

// Need to use volatile temporary variables to prevent the compiler from precomputing math function results, which can return
// different values in the last bit or two from runtime versions of the same functions, breaking our binary comparison.
#define UNIT_TEST_UNARY_NOINT(X,Y,Z,W,OP,FUNC) do { \
	volatile float XF=(float)X, YF=(float)Y, ZF=(float)Z, WF=(float)W;						\
	volatile double XD=(double)X, YD=(double)Y, ZD=(double)Z, WD=(double)W;					\
	FUnitTestValue Input { FVector4f(X, Y, Z, W), FVector4(X, Y, Z, W) };					\
	FUnitTestValue ExpectedOutput{															\
		FVector4f(FUNC(XF), FUNC(YF), FUNC(ZF), FUNC(WF)),									\
		FVector4(FUNC(XD), FUNC(YD), FUNC(ZD), FUNC(WD)) };									\
	UnitTestUnaryOp(EPreshader2Opcode::OP, Input, ExpectedOutput); } while (0)

#define UNIT_TEST_BINARY_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC,SCALARA,SCALARB) do {					\
	volatile float AF=(float)A, BF=(float)B, CF=(float)C, DF=(float)D;										\
	volatile double AD=(double)A, BD=(double)B, CD=(double)C, DD=(double)D;									\
	volatile float XF=(float)X, YF=(float)Y, ZF=(float)Z, WF=(float)W;										\
	volatile double XD=(double)X, YD=(double)Y, ZD=(double)Z, WD=(double)W;									\
	FUnitTestValue InputA { FVector4f(A, B, C, D), FVector4(A, B, C, D), { A, B, C, D } };					\
	FUnitTestValue InputB { FVector4f(X, Y, Z, W), FVector4(X, Y, Z, W), { X, Y, Z, W } };					\
	FUnitTestValue ExpectedOutput{																			\
		FVector4f(FUNC(AF,XF),																				\
			FUNC(SCALARA ? AF : BF, SCALARB ? XF : YF),														\
			FUNC(SCALARA ? AF : CF, SCALARB ? XF : ZF),														\
			FUNC(SCALARA ? AF : DF, SCALARB ? XF : WF)),													\
		FVector4(FUNC(AD,XD),																				\
			FUNC(SCALARA ? AD : BD, SCALARB ? XD : YD),														\
			FUNC(SCALARA ? AD : CD, SCALARB ? XD : ZD),														\
			FUNC(SCALARA ? AD : DD, SCALARB ? XD : WD)),													\
		{ FUNC((int32)A,(int32)X),																			\
			FUNC((int32)(SCALARA ? A : B), (int32)(SCALARB ? X : Y)),										\
			FUNC((int32)(SCALARA ? A : C), (int32)(SCALARB ? X : Z)),										\
			FUNC((int32)(SCALARA ? A : D), (int32)(SCALARB ? X : W)) } };									\
	UnitTestBinaryOp(EPreshader2Opcode::OP, InputA, InputB, SCALARA, SCALARB, ExpectedOutput); } while(0)

#define UNIT_TEST_BINARY(A,B,C,D,X,Y,Z,W,OP,FUNC) \
	UNIT_TEST_BINARY_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, false, false);								\
	UNIT_TEST_BINARY_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, true, false);								\
	UNIT_TEST_BINARY_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, false, true);								\
	UNIT_TEST_BINARY_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, true, true)

#define UNIT_TEST_BINARY_NOINT_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC,SCALARA,SCALARB) do {				\
	volatile float AF=(float)A, BF=(float)B, CF=(float)C, DF=(float)D;										\
	volatile double AD=(double)A, BD=(double)B, CD=(double)C, DD=(double)D;									\
	volatile float XF=(float)X, YF=(float)Y, ZF=(float)Z, WF=(float)W;										\
	volatile double XD=(double)X, YD=(double)Y, ZD=(double)Z, WD=(double)W;									\
	FUnitTestValue InputA { FVector4f(A, B, C, D), FVector4(A, B, C, D) };									\
	FUnitTestValue InputB { FVector4f(X, Y, Z, W), FVector4(X, Y, Z, W) };									\
	FUnitTestValue ExpectedOutput{																			\
		FVector4f(FUNC(AF,XF),																				\
			FUNC(SCALARA ? AF : BF, SCALARB ? XF : YF),														\
			FUNC(SCALARA ? AF : CF, SCALARB ? XF : ZF),														\
			FUNC(SCALARA ? AF : DF, SCALARB ? XF : WF)),													\
		FVector4(FUNC(AD,XD),																				\
			FUNC(SCALARA ? AD : BD, SCALARB ? XD : YD),														\
			FUNC(SCALARA ? AD : CD, SCALARB ? XD : ZD),														\
			FUNC(SCALARA ? AD : DD, SCALARB ? XD : WD)) };													\
	UnitTestBinaryOp(EPreshader2Opcode::OP, InputA, InputB, SCALARA, SCALARB, ExpectedOutput); } while(0)

#define UNIT_TEST_BINARY_NOINT(A,B,C,D,X,Y,Z,W,OP,FUNC) \
	UNIT_TEST_BINARY_NOINT_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, false, false);						\
	UNIT_TEST_BINARY_NOINT_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, true, false);						\
	UNIT_TEST_BINARY_NOINT_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, false, true);						\
	UNIT_TEST_BINARY_NOINT_SCALAR_PERMUTATION(A,B,C,D,X,Y,Z,W,OP,FUNC, true, true)

#define UNIT_TEST_BINARY_CROSS(A,B,C,X,Y,Z) do {												\
	FUnitTestValue InputA { FVector4f(A, B, C, 0.0f), FVector4(A, B, C, 0.0) };					\
	FUnitTestValue InputB { FVector4f(X, Y, Z, 0.0f), FVector4(X, Y, Z, 0.0) };					\
	UnitTestCross(InputA, InputB); } while(0)

#define UNIT_TEST_BINARY_DOT(A,B,C,D,X,Y,Z,W) do {												\
	FUnitTestValue InputA { FVector4f(A, B, C, D), FVector4(A, B, C, D) };						\
	FUnitTestValue InputB { FVector4f(X, Y, Z, W), FVector4(X, Y, Z, W) };						\
	UnitTestDot(InputA, InputB); } while(0)

// Predicate op tests use explicit buffer placement, to cover overlap between inputs and outputs that FUnitTestContext doesn't model.
struct FPredicateTestContext
{
	static constexpr uint32 UnusedWord = 0xebebebeb;

	EPreshader2Opcode Op;
	TStaticArray<float, 32> Buffer;
	UE::Shader::FPreshaderData PreshaderData;

	explicit FPredicateTestContext(EPreshader2Opcode InOp)
		: Op(InOp)
	{
		Reset();
	}

	void Reset()
	{
		for (int32 Index = 0; Index < Buffer.Num(); ++Index)
		{
			Word(Index) = UnusedWord;
		}
		PreshaderData.Data.Empty();
	}

	uint32& Word(int32 Offset)
	{
		return ((uint32*)Buffer.GetData())[Offset];
	}

	void SetValue(int32 Offset, EPreshader2Type Type, int32 NumComponents, const FUnitTestValue& Value)
	{
		FMemory::Memcpy(&Word(Offset), Value.GetData(Type), NumComponents * FUnitTestValue::GetElementSize(Type));
	}

	void Evaluate()
	{
		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, Buffer);
		UE::Preshader2::Evaluate(DataContext);
	}

	void CheckWords(int32 Offset, const void* Expected, int32 NumWords, int32 Line)
	{
		checkf(FMemory::Memcmp(&Word(Offset), Expected, NumWords * sizeof(uint32)) == 0, TEXT("Unit Test Fail:  %s  line %d"), GPreshader2OpcodeNames[(int32)Op], Line);
	}

	// Words in [Begin, End) must not have been written.
	void CheckUnused(int32 Begin, int32 End, int32 Line)
	{
		for (int32 Index = Begin; Index < End; ++Index)
		{
			checkf(Word(Index) == UnusedWord, TEXT("Unit Test Fail:  %s  unexpected write at %d, line %d"), GPreshader2OpcodeNames[(int32)Op], Index, Line);
		}
	}
};

static int32 ReferenceLogical(EPreshader2Opcode Op, int32 A, int32 B)
{
	switch (Op)
	{
		case EPreshader2Opcode::Not:	return A ? 0 : 1;
		case EPreshader2Opcode::And:	return (A && B) ? 1 : 0;
		default:						return (A || B) ? 1 : 0;
	}
}

static void UnitTestLogical(EPreshader2Opcode Op)
{
	FPredicateTestContext Context(Op);
	const bool bUnary = Op == EPreshader2Opcode::Not;

	FUnitTestValue InputA;
	FUnitTestValue InputB;
	const int32 ValuesA[] = { 1, 0, 1, 0 };
	const int32 ValuesB[] = { 1, 1, 0, 0 };
	FMemory::Memcpy(InputA.Integer, ValuesA, sizeof(ValuesA));
	FMemory::Memcpy(InputB.Integer, ValuesB, sizeof(ValuesB));

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		for (int32 ScalarMask = 0; ScalarMask < 4; ++ScalarMask)
		{
			const bool bScalarA = (ScalarMask & 1) != 0;
			const bool bScalarB = (ScalarMask & 2) != 0;
			if (bUnary && bScalarB)
			{
				continue;
			}

			int32 Expected[4];
			for (int32 Index = 0; Index < Dimension; ++Index)
			{
				Expected[Index] = ReferenceLogical(Op, ValuesA[bScalarA ? 0 : Index], ValuesB[bScalarB ? 0 : Index]);
			}

			// Separate source and destination offsets
			Context.Reset();
			EmitLogicalOp(Context.PreshaderData, Op, Dimension, 0, 8, 16, bScalarA, bScalarB);
			Context.SetValue(8, EPreshader2Type::Integer, bScalarA ? 1 : Dimension, InputA);
			Context.SetValue(16, EPreshader2Type::Integer, bScalarB ? 1 : Dimension, InputB);
			Context.Evaluate();
			Context.CheckWords(0, Expected, Dimension, __LINE__);
			Context.CheckUnused(Dimension, 8, __LINE__);

			// In place, including a scalar first input broadcast over its own location
			Context.Reset();
			EmitLogicalOp(Context.PreshaderData, Op, Dimension, 0, 0, 16, bScalarA, bScalarB);
			Context.SetValue(0, EPreshader2Type::Integer, bScalarA ? 1 : Dimension, InputA);
			Context.SetValue(16, EPreshader2Type::Integer, bScalarB ? 1 : Dimension, InputB);
			Context.Evaluate();
			Context.CheckWords(0, Expected, Dimension, __LINE__);
			Context.CheckUnused(Dimension, 8, __LINE__);

			// Reuse of the previous result as the first input
			if (!bScalarA)
			{
				Context.Reset();
				EmitConstantOp(Context.PreshaderData, EPreshader2Type::Integer, Dimension, 0, InputA.Integer);
				EmitLogicalOp(Context.PreshaderData, Op, Dimension, 0, 0, 16, false, bScalarB, true);
				Context.SetValue(16, EPreshader2Type::Integer, bScalarB ? 1 : Dimension, InputB);
				Context.Evaluate();
				Context.CheckWords(0, Expected, Dimension, __LINE__);
				Context.CheckUnused(Dimension, 8, __LINE__);
			}

			// Result shifted one word below the second input, so writing result component 1 clobbers input component 0
			if (!bUnary && !bScalarB && Dimension > 1)
			{
				Context.Reset();
				EmitLogicalOp(Context.PreshaderData, Op, Dimension, 0, 8, 1, bScalarA, bScalarB);
				Context.SetValue(8, EPreshader2Type::Integer, bScalarA ? 1 : Dimension, InputA);
				Context.SetValue(1, EPreshader2Type::Integer, Dimension, InputB);
				Context.Evaluate();
				Context.CheckWords(0, Expected, Dimension, __LINE__);
			}
		}
	}
}

template<typename T>
static int32 ReferenceCompare(EPreshader2Opcode Op, T A, T B)
{
	if constexpr (std::is_floating_point_v<T>)
	{
		if (FMath::IsNaN(A) || FMath::IsNaN(B))
		{
			return Op == EPreshader2Opcode::NotEqual ? 1 : 0;
		}
	}

	switch (Op)
	{
		case EPreshader2Opcode::LessThan:			return A < B;
		case EPreshader2Opcode::LessThanOrEqual:	return A <= B;
		case EPreshader2Opcode::Equal:				return A == B;
		default:									return A != B;
	}
}

static int32 ReferenceCompare(EPreshader2Opcode Op, EPreshader2Type Type, const FUnitTestValue& A, int32 AIndex, const FUnitTestValue& B, int32 BIndex)
{
	switch (Type)
	{
		case EPreshader2Type::Float:	return ReferenceCompare(Op, A.Float[AIndex], B.Float[BIndex]);
		case EPreshader2Type::Double:	return ReferenceCompare(Op, A.Double[AIndex], B.Double[BIndex]);
		default:						return ReferenceCompare(Op, A.Integer[AIndex], B.Integer[BIndex]);
	}
}

static void UnitTestCompare(EPreshader2Opcode Op)
{
	FPredicateTestContext Context(Op);

	// Covers less, equal, greater, NaN on either side, and signed zero.
	const float NaNFloat = BitCast<float>(0x7fc00000u);
	const double NaNDouble = BitCast<double>(0x7ff8000000000000ull);
	FUnitTestValue InputA { FVector4f(1.0f, 2.0f, NaNFloat, -0.0f), FVector4(1.0, 2.0, NaNDouble, -0.0), { 1, 2, 3, -4 } };
	FUnitTestValue InputB { FVector4f(2.0f, 2.0f, 1.0f, 0.0f), FVector4(2.0, 2.0, 1.0, 0.0), { 2, 2, 1, -4 } };
	FUnitTestValue InputBNaN { FVector4f(NaNFloat, 0.0f, NaNFloat, -1.0f), FVector4(NaNDouble, 0.0, NaNDouble, -1.0), { 0, 5, -3, 7 } };

	for (const FUnitTestValue* SecondInput : { &InputB, &InputBNaN })
	{
		for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
		{
			for (int32 TypeIndex = 0; TypeIndex <= (int32)EPreshader2Type::Integer; ++TypeIndex)
			{
				EPreshader2Type Type = (EPreshader2Type)TypeIndex;
				const int32 WordsPerComponent = Type == EPreshader2Type::Double ? 2 : 1;

				for (int32 ScalarMask = 0; ScalarMask < 4; ++ScalarMask)
				{
					const bool bScalarA = (ScalarMask & 1) != 0;
					const bool bScalarB = (ScalarMask & 2) != 0;

					int32 Expected[4];
					for (int32 Index = 0; Index < Dimension; ++Index)
					{
						Expected[Index] = ReferenceCompare(Op, Type, InputA, bScalarA ? 0 : Index, *SecondInput, bScalarB ? 0 : Index);
					}

					// Separate source and destination offsets
					Context.Reset();
					EmitCompareOp(Context.PreshaderData, Op, Type, Dimension, 0, 8, 16, bScalarA, bScalarB);
					Context.SetValue(8, Type, bScalarA ? 1 : Dimension, InputA);
					Context.SetValue(16, Type, bScalarB ? 1 : Dimension, *SecondInput);
					Context.Evaluate();
					Context.CheckWords(0, Expected, Dimension, __LINE__);
					Context.CheckUnused(Dimension, 8, __LINE__);

					// In place, where a double input is twice as wide as the integer result written over it
					Context.Reset();
					EmitCompareOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, 16, bScalarA, bScalarB);
					Context.SetValue(0, Type, bScalarA ? 1 : Dimension, InputA);
					Context.SetValue(16, Type, bScalarB ? 1 : Dimension, *SecondInput);
					Context.Evaluate();
					Context.CheckWords(0, Expected, Dimension, __LINE__);

					if (!bScalarA)
					{
						// Reuse of the previous result as the first input
						Context.Reset();
						EmitConstantOp(Context.PreshaderData, Type, Dimension, 0, InputA.GetData(Type));
						EmitCompareOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, 16, false, bScalarB, true);
						Context.SetValue(16, Type, bScalarB ? 1 : Dimension, *SecondInput);
						Context.Evaluate();
						Context.CheckWords(0, Expected, Dimension, __LINE__);

						// The comparison leaves an integer result behind, so a following reuse op must read predicates
						Context.Reset();
						EmitConstantOp(Context.PreshaderData, Type, Dimension, 0, InputA.GetData(Type));
						EmitCompareOp(Context.PreshaderData, Op, Type, Dimension, 0, 0, 16, false, bScalarB, true);
						EmitLogicalOp(Context.PreshaderData, EPreshader2Opcode::Not, Dimension, 0, 0, 0, false, false, true);
						Context.SetValue(16, Type, bScalarB ? 1 : Dimension, *SecondInput);
						Context.Evaluate();

						int32 ExpectedNot[4];
						for (int32 Index = 0; Index < Dimension; ++Index)
						{
							ExpectedNot[Index] = Expected[Index] ^ 1;
						}
						Context.CheckWords(0, ExpectedNot, Dimension, __LINE__);
						Context.CheckUnused(Dimension * WordsPerComponent, 8, __LINE__);
					}

					// Result overlapping the second input two words in, so result components land on unread input words
					if (!bScalarB && Dimension > 2)
					{
						Context.Reset();
						EmitCompareOp(Context.PreshaderData, Op, Type, Dimension, 0, 16, 2, bScalarA, bScalarB);
						Context.SetValue(16, Type, bScalarA ? 1 : Dimension, InputA);
						Context.SetValue(2, Type, Dimension, *SecondInput);
						Context.Evaluate();
						Context.CheckWords(0, Expected, Dimension, __LINE__);
					}
				}
			}
		}
	}
}

static void UnitTestSelect()
{
	FPredicateTestContext Context(EPreshader2Opcode::Select);

	// NaN payloads and negative zero verify the selected bits are copied exactly.
	FUnitTestValue InputA {
		FVector4f(1.5f, BitCast<float>(0x7fc12345u), -0.0f, 3.0f),
		FVector4(1.5, BitCast<double>(0x7ff8000012345678ull), -0.0, 3.0),
		{ 1, 2, 3, 4 } };
	FUnitTestValue InputB {
		FVector4f(10.0f, 20.0f, BitCast<float>(0xffc54321u), -0.0f),
		FVector4(10.0, 20.0, BitCast<double>(0xfff8000087654321ull), -0.0),
		{ -1, -2, -3, -4 } };
	FUnitTestValue Condition;
	const int32 ConditionValues[] = { 1, 0, 0, 1 };
	FMemory::Memcpy(Condition.Integer, ConditionValues, sizeof(ConditionValues));

	for (int32 Dimension = 1; Dimension <= 4; ++Dimension)
	{
		for (int32 TypeIndex = 0; TypeIndex <= (int32)EPreshader2Type::Integer; ++TypeIndex)
		{
			EPreshader2Type Type = (EPreshader2Type)TypeIndex;
			const int32 WordsPerComponent = Type == EPreshader2Type::Double ? 2 : 1;
			const int32 ElementSize = FUnitTestValue::GetElementSize(Type);

			for (int32 ScalarMask = 0; ScalarMask < 8; ++ScalarMask)
			{
				const bool bScalarCondition = (ScalarMask & 1) != 0;
				const bool bScalarA = (ScalarMask & 2) != 0;
				const bool bScalarB = (ScalarMask & 4) != 0;

				uint32 Expected[8];
				for (int32 Index = 0; Index < Dimension; ++Index)
				{
					const bool bTrue = ConditionValues[bScalarCondition ? 0 : Index] != 0;
					const uint8* Source = bTrue
						? (const uint8*)InputA.GetData(Type) + (bScalarA ? 0 : Index) * ElementSize
						: (const uint8*)InputB.GetData(Type) + (bScalarB ? 0 : Index) * ElementSize;
					FMemory::Memcpy(&Expected[Index * WordsPerComponent], Source, ElementSize);
				}
				const int32 ResultWords = Dimension * WordsPerComponent;

				// Separate source and destination offsets
				Context.Reset();
				EmitSelectOp(Context.PreshaderData, Type, Dimension, 0, 24, 8, 16, bScalarCondition, bScalarA, bScalarB);
				Context.SetValue(24, EPreshader2Type::Integer, bScalarCondition ? 1 : Dimension, Condition);
				Context.SetValue(8, Type, bScalarA ? 1 : Dimension, InputA);
				Context.SetValue(16, Type, bScalarB ? 1 : Dimension, InputB);
				Context.Evaluate();
				Context.CheckWords(0, Expected, ResultWords, __LINE__);
				Context.CheckUnused(ResultWords, 8, __LINE__);

				// In place
				Context.Reset();
				EmitSelectOp(Context.PreshaderData, Type, Dimension, 0, 24, 0, 16, bScalarCondition, bScalarA, bScalarB);
				Context.SetValue(24, EPreshader2Type::Integer, bScalarCondition ? 1 : Dimension, Condition);
				Context.SetValue(0, Type, bScalarA ? 1 : Dimension, InputA);
				Context.SetValue(16, Type, bScalarB ? 1 : Dimension, InputB);
				Context.Evaluate();
				Context.CheckWords(0, Expected, ResultWords, __LINE__);

				// Reuse of the previous result as the first value
				if (!bScalarA)
				{
					Context.Reset();
					EmitConstantOp(Context.PreshaderData, Type, Dimension, 0, InputA.GetData(Type));
					EmitSelectOp(Context.PreshaderData, Type, Dimension, 0, 24, 0, 16, bScalarCondition, false, bScalarB, true);
					Context.SetValue(24, EPreshader2Type::Integer, bScalarCondition ? 1 : Dimension, Condition);
					Context.SetValue(16, Type, bScalarB ? 1 : Dimension, InputB);
					Context.Evaluate();
					Context.CheckWords(0, Expected, ResultWords, __LINE__);
					Context.CheckUnused(ResultWords, 8, __LINE__);
				}

				// Result over the condition, where a wider result component clobbers later condition components
				Context.Reset();
				EmitSelectOp(Context.PreshaderData, Type, Dimension, 0, 0, 8, 16, bScalarCondition, bScalarA, bScalarB);
				Context.SetValue(0, EPreshader2Type::Integer, bScalarCondition ? 1 : Dimension, Condition);
				Context.SetValue(8, Type, bScalarA ? 1 : Dimension, InputA);
				Context.SetValue(16, Type, bScalarB ? 1 : Dimension, InputB);
				Context.Evaluate();
				Context.CheckWords(0, Expected, ResultWords, __LINE__);

				// Result overlapping the second value two components in
				if (!bScalarB && Dimension > 2)
				{
					Context.Reset();
					EmitSelectOp(Context.PreshaderData, Type, Dimension, 0, 24, 16, WordsPerComponent * 2, bScalarCondition, bScalarA, bScalarB);
					Context.SetValue(24, EPreshader2Type::Integer, bScalarCondition ? 1 : Dimension, Condition);
					Context.SetValue(16, Type, bScalarA ? 1 : Dimension, InputA);
					Context.SetValue(WordsPerComponent * 2, Type, Dimension, InputB);
					Context.Evaluate();
					Context.CheckWords(0, Expected, ResultWords, __LINE__);
				}
			}
		}
	}
}

static void UnitTestPackedBool()
{
	const int32 BitOffsets[] = { 0, 1, 5, 28, 29, 31 };
	const uint32 Patterns[] = { 0x00000000u, 0xffffffffu, 0xa5a5a5a5u, 0x5a5a5a5au, 0x80000001u };

	// Packed words live at word 9 (buffer element 2, component y) and word 13, away from the result at offset 0.
	const int32 PackedWord = 9;
	const int32 OtherPackedWord = 13;

	FPredicateTestContext UnpackContext(EPreshader2Opcode::UnpackBool);
	FPredicateTestContext PackContext(EPreshader2Opcode::PackBool);

	for (int32 BitOffset : BitOffsets)
	{
		for (int32 Dimension = 1; Dimension <= 4 && BitOffset + Dimension <= 32; ++Dimension)
		{
			const uint32 FieldMask = ((1u << Dimension) - 1u) << BitOffset;

			for (uint32 Pattern : Patterns)
			{
				int32 Expected[4];
				for (int32 Index = 0; Index < Dimension; ++Index)
				{
					Expected[Index] = (Pattern >> (BitOffset + Index)) & 1;
				}

				// Unpack to a separate location
				UnpackContext.Reset();
				EmitUnpackBoolOp(UnpackContext.PreshaderData, Dimension, 0, PackedWord * 32 + BitOffset);
				UnpackContext.Word(PackedWord) = Pattern;
				UnpackContext.Evaluate();
				UnpackContext.CheckWords(0, Expected, Dimension, __LINE__);
				UnpackContext.CheckUnused(Dimension, PackedWord, __LINE__);
				checkf(UnpackContext.Word(PackedWord) == Pattern, TEXT("Unit Test Fail:  UnpackBool modified its source"));

				// Unpack over the packed word itself
				UnpackContext.Reset();
				EmitUnpackBoolOp(UnpackContext.PreshaderData, Dimension, PackedWord, PackedWord * 32 + BitOffset);
				UnpackContext.Word(PackedWord) = Pattern;
				UnpackContext.Evaluate();
				UnpackContext.CheckWords(PackedWord, Expected, Dimension, __LINE__);

				// Pack into words with different backgrounds, setting and clearing bits while preserving all neighboring bits
				for (uint32 Background : Patterns)
				{
					PackContext.Reset();
					EmitPackBoolOp(PackContext.PreshaderData, Dimension, PackedWord * 32 + BitOffset, 0);
					FMemory::Memcpy(&PackContext.Word(0), Expected, Dimension * sizeof(int32));
					PackContext.Word(PackedWord) = Background;
					PackContext.Evaluate();

					const uint32 ExpectedWord = (Background & ~FieldMask) | (Pattern & FieldMask);
					checkf(PackContext.Word(PackedWord) == ExpectedWord, TEXT("Unit Test Fail:  PackBool  bit %d  dimension %d  background %08x  value %08x"), BitOffset, Dimension, Background, Pattern);
					PackContext.CheckUnused(Dimension, PackedWord, __LINE__);
					PackContext.CheckUnused(PackedWord + 1, 32, __LINE__);
				}

				// Round trip from one packed location to another via predicates, at a different bit position
				const int32 OtherBitOffset = 32 - Dimension - (BitOffset & 3);
				const uint32 OtherFieldMask = ((1u << Dimension) - 1u) << OtherBitOffset;
				PackContext.Reset();
				EmitUnpackBoolOp(PackContext.PreshaderData, Dimension, 0, PackedWord * 32 + BitOffset);
				EmitPackBoolOp(PackContext.PreshaderData, Dimension, OtherPackedWord * 32 + OtherBitOffset, 0);
				PackContext.Word(PackedWord) = Pattern;
				PackContext.Word(OtherPackedWord) = ~Pattern;
				PackContext.Evaluate();

				const uint32 ExpectedOtherWord = (~Pattern & ~OtherFieldMask) | ((((Pattern & FieldMask) >> BitOffset) << OtherBitOffset) & OtherFieldMask);
				checkf(PackContext.Word(OtherPackedWord) == ExpectedOtherWord, TEXT("Unit Test Fail:  PackBool round trip  bit %d  dimension %d"), BitOffset, Dimension);
			}
		}
	}
}

// Builds bytecode with unique registers, then fixes up and compresses it.  Verifies evaluation, which variants were chosen, and that the
// type remembered after each op lets following reuse ops decode their input correctly.
static void UnitTestPredicateFixup()
{
	using namespace UE::Shader;

	FUnitTestValue InputA { FVector4f(1.0f, 5.0f, 3.0f, 0.0f), FVector4() };
	FUnitTestValue InputB { FVector4f(2.0f, 2.0f, 3.0f, 0.0f), FVector4() };
	FUnitTestValue SelectA { FVector4f(10.0f, 20.0f, 30.0f, 0.0f), FVector4() };
	FUnitTestValue SelectB { FVector4f(-1.0f, -2.0f, -3.0f, 0.0f), FVector4() };

	// Register remapping, with the register's role.  Packed registers remap to bit offsets rather than word offsets.
	TArray<uint16> Remap;
	Remap.SetNumZeroed(18);
	Remap[1] = 0;						// A
	Remap[2] = 4;						// B
	Remap[3] = 0;						// A < B, written over A
	Remap[4] = 0;						// Not(3), reusing the comparison result
	Remap[5] = 8;						// SelectA
	Remap[6] = 12;						// SelectB
	Remap[7] = 8;						// Select(4, 5, 6), in place over SelectA
	Remap[8] = 20 * 32 + 29;			// Packed output in the top three bits of a word
	Remap[9] = 21 * 32 + 29;			// Packed input in the top three bits of a word
	Remap[10] = 16;						// UnpackBool(9)
	Remap[11] = 28;						// And(10, 4)
	Remap[12] = 24;						// Select(10, 4, 11) on predicates
	Remap[13] = 0;						// SelectA < SelectB
	Remap[14] = 0;						// Float select in place over the comparison
	Remap[15] = 0;						// SelectA < SelectB
	Remap[16] = 0;						// Integer select in place over the comparison
	Remap[17] = 4;						// Integer select second value

	FPreshaderData PreFixup;
	PreFixup.bPreFixup = true;
	EmitCompareOp(PreFixup, EPreshader2Opcode::LessThan, EPreshader2Type::Float, 3, 3, 1, 2, false, false);
	EmitLogicalOp(PreFixup, EPreshader2Opcode::Not, 3, 4, 3, 0, false, false);
	EmitSelectOp(PreFixup, EPreshader2Type::Float, 3, 7, 4, 5, 6, false, false, false);
	EmitUnpackBoolOp(PreFixup, 3, 10, 9);
	EmitLogicalOp(PreFixup, EPreshader2Opcode::And, 3, 11, 10, 4, false, false);
	EmitSelectOp(PreFixup, EPreshader2Type::Integer, 3, 12, 10, 4, 11, false, false, false);
	EmitPackBoolOp(PreFixup, 3, 8, 12);

	// A float select over a register a comparison just wrote must not become a reuse variant, as the remembered type is integer.
	// An integer select in the same position can.
	EmitCompareOp(PreFixup, EPreshader2Opcode::LessThan, EPreshader2Type::Float, 3, 13, 5, 6, false, false);
	EmitSelectOp(PreFixup, EPreshader2Type::Float, 3, 14, 13, 13, 6, false, false, false);
	EmitCompareOp(PreFixup, EPreshader2Opcode::LessThan, EPreshader2Type::Float, 3, 15, 5, 6, false, false);
	EmitSelectOp(PreFixup, EPreshader2Type::Integer, 3, 16, 15, 15, 17, false, false, false);

	FPreshaderData Fixed;
	FixupAndCompress(Fixed, PreFixup, Remap);

	const EPreshader2Opcode ExpectedOpcodes[] =
	{
		EPreshader2Opcode::LessThan_InPlace,
		EPreshader2Opcode::Not_Reuse,
		EPreshader2Opcode::Select_InPlace,
		EPreshader2Opcode::UnpackBool,
		EPreshader2Opcode::And,
		EPreshader2Opcode::Select,
		EPreshader2Opcode::PackBool,
		EPreshader2Opcode::LessThan,
		EPreshader2Opcode::Select_InPlace,
		EPreshader2Opcode::LessThan,
		EPreshader2Opcode::Select_Reuse,
	};
	const int32 ExpectedSizes[] = { 6, 1, 8, 6, 8, 10, 6, 8, 8, 8, 5 };
	const int32 NumEvaluatedOps = 7;

	int32 ByteOffset = 0;
	int32 EvaluatedSize = 0;
	for (int32 OpIndex = 0; OpIndex < UE_ARRAY_COUNT(ExpectedOpcodes); ++OpIndex)
	{
		checkf(Fixed.Data[ByteOffset] == (uint8)ExpectedOpcodes[OpIndex], TEXT("Unit Test Fail:  fixup op %d expected %s, found %s"), OpIndex, GPreshader2OpcodeNames[(int32)ExpectedOpcodes[OpIndex]], GPreshader2OpcodeNames[Fixed.Data[ByteOffset]]);
		ByteOffset += ExpectedSizes[OpIndex];
		if (OpIndex == NumEvaluatedOps - 1)
		{
			EvaluatedSize = ByteOffset;
		}
	}
	check(ByteOffset == Fixed.Data.Num());

	// Evaluate the compressed bytecode, leaving out the trailing ops that only check variant selection.
	FPredicateTestContext Context(EPreshader2Opcode::Invalid);
	Context.PreshaderData.Data.Append(Fixed.Data.GetData(), EvaluatedSize);
	Context.PreshaderData.bPreshader2 = true;
	Context.SetValue(0, EPreshader2Type::Float, 3, InputA);
	Context.SetValue(4, EPreshader2Type::Float, 3, InputB);
	Context.SetValue(8, EPreshader2Type::Float, 3, SelectA);
	Context.SetValue(12, EPreshader2Type::Float, 3, SelectB);
	Context.Word(20) = 0x7fffffffu;
	Context.Word(21) = 0xa0000000u;
	Context.Evaluate();

	// A < B = { 1, 0, 0 }, Not = { 0, 1, 1 }, Select(Not, SelectA, SelectB) = { -1, 20, 30 }
	const int32 ExpectedNot[] = { 0, 1, 1 };
	const float ExpectedSelect[] = { -1.0f, 20.0f, 30.0f };
	Context.CheckWords(0, ExpectedNot, 3, __LINE__);
	Context.CheckWords(8, ExpectedSelect, 3, __LINE__);

	// Unpacked bits 29-31 of 0xa0000000 = { 1, 0, 1 }, And with Not = { 0, 0, 1 }, Select(Unpacked, Not, And) = { 0, 0, 1 }
	const int32 ExpectedUnpacked[] = { 1, 0, 1 };
	const int32 ExpectedAnd[] = { 0, 0, 1 };
	const int32 ExpectedPredicateSelect[] = { 0, 0, 1 };
	Context.CheckWords(16, ExpectedUnpacked, 3, __LINE__);
	Context.CheckWords(28, ExpectedAnd, 3, __LINE__);
	Context.CheckWords(24, ExpectedPredicateSelect, 3, __LINE__);

	// { 0, 0, 1 } packed into bits 29-31 clears bits 29 and 30 and sets bit 31, leaving the other bits set.
	checkf(Context.Word(20) == 0x9fffffffu, TEXT("Unit Test Fail:  fixup PackBool wrote %08x"), Context.Word(20));
}

static void UnitTestPredicatePrint()
{
	using namespace UE::Shader;

	FPreshaderData Data;
	EmitUnpackBoolOp(Data, 1, 0, 9 * 32 + 3);
	EmitCompareOp(Data, EPreshader2Opcode::LessThan, EPreshader2Type::Float, 2, 4, 8, 12, false, true);
	EmitLogicalOp(Data, EPreshader2Opcode::And, 2, 4, 4, 0, false, true);
	EmitLogicalOp(Data, EPreshader2Opcode::Not, 2, 4, 4, 0, false, false, true);
	EmitSelectOp(Data, EPreshader2Type::Float, 2, 16, 4, 20, 24, false, false, true);
	EmitPackBoolOp(Data, 2, 10 * 32 + 30, 4);

	const FPrintParameterInfo ParameterInfos[] =
	{
		{ FScriptName(FName("Flag")), 9 * 32 + 3, 1, false, true },
		{ FScriptName(FName("Threshold")), 12, 1, false, false },
	};

	TArray<FString> Instructions;
	Print(Data, ParameterInfos, Instructions);

	const TCHAR* ExpectedInstructions[] =
	{
		TEXT("[0].x = UnpackBool([2].y bit 3 \"Flag\")  bool"),
		TEXT("[1].xy = LessThan([2].xy, [3].x \"Threshold\")  float2 -> bool2"),
		TEXT("[1].xy = And_InPlace([1].xy, [0].x)  bool2"),
		TEXT("[1].xy = Not_Reuse([1].xy)  bool2"),
		TEXT("[4].xy = Select([1].xy, [5].xy, [6].x)  float2"),
		TEXT("[2].z bits 30-31 = PackBool([1].xy)  bool2"),
	};
	check(Instructions.Num() == UE_ARRAY_COUNT(ExpectedInstructions));
	for (int32 Index = 0; Index < Instructions.Num(); ++Index)
	{
		checkf(Instructions[Index] == ExpectedInstructions[Index], TEXT("Unit Test Fail:  print expected \"%s\", found \"%s\""), ExpectedInstructions[Index], *Instructions[Index]);
	}

	// Pre-fixup, packed locations print as registers.
	FPreshaderData PreFixup;
	PreFixup.bPreFixup = true;
	EmitUnpackBoolOp(PreFixup, 1, 2, 1);
	EmitPackBoolOp(PreFixup, 1, 3, 2);

	Instructions.Empty();
	Print(PreFixup, {}, Instructions);
	check(Instructions.Num() == 2);
	checkf(Instructions[0] == TEXT("_2.x = UnpackBool(_1)  bool"), TEXT("Unit Test Fail:  print found \"%s\""), *Instructions[0]);
	checkf(Instructions[1] == TEXT("_3 = PackBool(_2.x)  bool"), TEXT("Unit Test Fail:  print found \"%s\""), *Instructions[1]);
}

static void UnitTestPredicates()
{
	UnitTestLogical(EPreshader2Opcode::Not);
	UnitTestLogical(EPreshader2Opcode::And);
	UnitTestLogical(EPreshader2Opcode::Or);

	for (int32 Op = (int32)EPreshader2Opcode::CompareFirst; Op <= (int32)EPreshader2Opcode::CompareLast; Op += 3)
	{
		UnitTestCompare((EPreshader2Opcode)Op);
	}

	UnitTestSelect();
	UnitTestPackedBool();
	UnitTestPredicateFixup();
	UnitTestPredicatePrint();
}

//-V:UNIT_TEST:567
void UnitTest()
{
	UnitTestPredicates();

	UNIT_TEST_UNARY(-1, 2, -3, 4, Abs, FMath::Abs);
	UNIT_TEST_UNARY(5, -6, 7, -8, Abs, FMath::Abs);
	UNIT_TEST_UNARY(-1, 2, -3, 4, Negate, FOpNegate::Call);
	UNIT_TEST_UNARY(5, -6, 7, -8, Negate, FOpNegate::Call);
	UNIT_TEST_UNARY(-1, 0, 1, 2, Saturate, FOpSaturate::Call);
	UNIT_TEST_UNARY(2, 1, 0, -1, Saturate, FOpSaturate::Call);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Saturate, FOpSaturate::Call);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Saturate, FOpSaturate::Call);
	UNIT_TEST_UNARY(-1, 2, -3, 4, Sign, FMath::Sign);
	UNIT_TEST_UNARY(5, -6, 7, -8, Sign, FMath::Sign);

	UNIT_TEST_UNARY_NOINT(-1.25, -1.0, -0.75, -0.5, ACos, FMath::Acos);
	UNIT_TEST_UNARY_NOINT(-0.25, 0.0, 0.25, 0.5, ACos, FMath::Acos);
	UNIT_TEST_UNARY_NOINT(0.5, 0.75, 1.0, 1.25, ACos, FMath::Acos);
	UNIT_TEST_UNARY_NOINT(-1.25, -1.0, -0.75, -0.5, ASin, FMath::Asin);
	UNIT_TEST_UNARY_NOINT(-0.25, 0.0, 0.25, 0.5, ASin, FMath::Asin);
	UNIT_TEST_UNARY_NOINT(0.5, 0.75, 1.0, 1.25, ASin, FMath::Asin);
	UNIT_TEST_UNARY_NOINT(-1.25, -1.0, -0.75, -0.5, ATan, FMath::Atan);
	UNIT_TEST_UNARY_NOINT(-0.25, 0.0, 0.25, 0.5, ATan, FMath::Atan);
	UNIT_TEST_UNARY_NOINT(0.5, 0.75, 1.0, 1.25, ATan, FMath::Atan);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Ceil, FMath::CeilToFloat);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Ceil, FMath::CeilToFloat);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Cos, FMath::Cos);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Exponential, FMath::Exp);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Exponential2, FMath::Exp2);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Floor, FMath::FloorToFloat);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Floor, FMath::FloorToFloat);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Frac, FMath::Frac);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Frac, FMath::Frac);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Fractional, FMath::Fractional);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Fractional, FMath::Fractional);
	UNIT_TEST_UNARY_NOINT(0.5, 1.0, 1.5, 2.0, Logarithm, FMath::Loge);
	UNIT_TEST_UNARY_NOINT(0.5, 1.0, 1.5, 2.0, Logarithm10, FOpLogarithm10::Call);
	UNIT_TEST_UNARY_NOINT(0.5, 1.0, 1.5, 2.0, Logarithm2, FMath::Log2);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Reciprocal, FOpReciprocal::Call);
	UNIT_TEST_UNARY_NOINT(-0.000000000000001f, 0.0f, 0.000000000000001f, 2.0f, Reciprocal, FOpReciprocal::Call);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Round, FMath::RoundToFloat);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Round, FMath::RoundToFloat);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Sin, FMath::Sin);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Sqrt, FMath::Sqrt);
	UNIT_TEST_UNARY_NOINT(1, 2, 3, 4, Tan, FMath::Tan);
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, Truncate, FMath::TruncToFloat);
	UNIT_TEST_UNARY_NOINT(0.75, 1.25, 0.75, 1.25, Truncate, FMath::TruncToFloat);

	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Add, FOpAdd::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Divide, FOpDivide::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Fmod, FOpFmod::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Max, FMath::Max);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Min, FMath::Min);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Multiply, FOpMultiply::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, Subtract, FOpSubtract::Call);

	UNIT_TEST_BINARY_NOINT(2, 3, 40, 50, 60, 70, 8, 9, ATan2, FMath::Atan2);

	UNIT_TEST_BINARY_CROSS(1, -2, 3, -4, 5, -6);
	UNIT_TEST_BINARY_DOT(0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5, 4.0);

	UnitTestCast();
	UnitTestLength();
	UnitTestNormalize();

	// Exhaustively test a bunch of move permutations
	for (uint16 IndexA = 0; IndexA < 8; ++IndexA)
	{
		// Permutations with one input
		UnitTestMove({ IndexA });

		for (uint16 IndexB = 0; IndexB < 8; ++IndexB)
		{
			// Permutations with two inputs
			UnitTestMove({ IndexA, IndexB });

			for (uint16 IndexC = 0; IndexC < 8; ++IndexC)
			{
				// Permutations with three inputs
				UnitTestMove({ IndexA, IndexB, IndexC });

				for (uint16 IndexD = 0; IndexD < 8; ++IndexD)
				{
					// Permutations with four inputs
					UnitTestMove({ IndexA, IndexB, IndexC, IndexD });
				}
			}
		}
	}

	// Note that "Constant" op is unit tested by unary and binary ops when testing "Reuse" opcode variants,
	// so we don't need a separate unit test for that.
}

}  // namespace UE::Preshader2