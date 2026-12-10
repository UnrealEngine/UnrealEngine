// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/Preshader2.h"
#include "Shader/Preshader2Private.h"
#include "Misc/LargeWorldRenderPosition.h"

namespace UE::Preshader2
{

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
static void OpEvaluate(const FOpConstant&, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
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

static void OpEvaluate(const FOpMove&, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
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

static void OpEvaluate(const FOpMoveForFixup&, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(!"Attempting to evaluate wrong version of Move op!  Must call FixupAndCompress after using EmitMoveOpForFixup.");
	UE_ASSUME(false);
}

static void OpEvaluate(const FOpUnpackBool&, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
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

static void OpEvaluate(const FOpPackBool&, TArrayView<float> Buffer, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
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
		OpEvaluate(FOp ## OP_NAME(), DataContext.ResultsBuffer, OpcodePtr, Type, Dimension, ResultOffset);										\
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


void Evaluate(UE::Shader::FPreshaderDataContext& DataContext)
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

} // namespace UE::Preshader2
