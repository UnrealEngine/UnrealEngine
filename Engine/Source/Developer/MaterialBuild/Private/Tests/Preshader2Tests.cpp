// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Shader/Preshader2Build.h"
#include "Shader/Preshader2Private.h"
#include "Containers/StaticArray.h"
#include "Misc/LargeWorldRenderPosition.h"

namespace UE::Preshader2
{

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

		checkf(FMemory::Memcmp(ResultsBuffer.GetData(), ExpectedOutput.GetData(Type), DataSize) == 0, TEXT("Unit Test Fail:  %s  %d  %d"), GetOpcodeName(Op), (int32)Type, InputDimension);

		// In-place ops that write to smaller types may not be able to unit test for unused bytes after the expected output.  In that case, we'll skip the test.
		if (bCheckUnused)
		{
			checkf(FMemory::Memcmp((uint8*)ResultsBuffer.GetData() + DataSize, UnusedMemoryPattern, 32 - DataSize) == 0, TEXT("Unit Test Failed:  %s  %d  %d"), GetOpcodeName(Op), (int32)Type, InputDimension);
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
	const bool bSupportsInteger = Op < EPreshader2Opcode::BinaryNoInt || (Op >= EPreshader2Opcode::BinaryUnclampedFirst && Op <= EPreshader2Opcode::BinaryUnclampedLast);
	int32 TypesToTest = bSupportsInteger ? 3 : 2;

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
		checkf(FMemory::Memcmp(&Word(Offset), Expected, NumWords * sizeof(uint32)) == 0, TEXT("Unit Test Fail:  %s  line %d"), GetOpcodeName(Op), Line);
	}

	// Words in [Begin, End) must not have been written.
	void CheckUnused(int32 Begin, int32 End, int32 Line)
	{
		for (int32 Index = Begin; Index < End; ++Index)
		{
			checkf(Word(Index) == UnusedWord, TEXT("Unit Test Fail:  %s  unexpected write at %d, line %d"), GetOpcodeName(Op), Index, Line);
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
		const EPreshader2Opcode ActualOpcode = static_cast<EPreshader2Opcode>(Fixed.Data[ByteOffset]);
		checkf(ActualOpcode == ExpectedOpcodes[OpIndex], TEXT("Unit Test Fail:  fixup op %d expected %s, found %s"), OpIndex, GetOpcodeName(ExpectedOpcodes[OpIndex]), GetOpcodeName(ActualOpcode));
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
	UNIT_TEST_UNARY_NOINT(-0.125, 0.125, -0.875, 0.875, ReciprocalUnclamped, FOpReciprocalUnclamped::Call);
	UNIT_TEST_UNARY_NOINT(-0.000000000000001f, 0.0f, 0.000000000000001f, 2.0f, ReciprocalUnclamped, FOpReciprocalUnclamped::Call);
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
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, DivideUnclamped, FOpDivideUnclamped::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 0, 70, 8, 9, DivideUnclamped, FOpDivideUnclamped::Call);
	UNIT_TEST_BINARY(2, 3, 40, 50, 60, 70, 8, 9, FmodUnclamped, FOpFmodUnclamped::Call);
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

} // namespace UE::Preshader2

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreshader2UnitTest, "System.Engine.Materials.Preshader2.UnitTest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPreshader2UnitTest::RunTest(const FString& Parameters)
{
	// Failures assert inside the unit test, naming the opcode and case.
	UE::Preshader2::UnitTest();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
