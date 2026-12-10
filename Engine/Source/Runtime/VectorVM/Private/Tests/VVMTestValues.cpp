// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestValues.h"

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMReference.h"

namespace VVMTest
{

namespace ValuesPrivate
{
	static const float GFloats[] = { 0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.5f, -2.5f, 1.5f, 3.75f, -7.25f, 100.0f, -1000.5f, 1.e-3f, -1.e-3f, 1.e-9f, 12345.678f, 0.3f, -0.7f, 7.0f, 64.0f };
	static const float GPositives[] = { 1.e-3f, 0.25f, 0.5f, 1.0f, 2.0f, 3.5f, 10.0f, 100.0f, 1234.5f, 0.01f, 7.0f, 42.0f };
	static const float GUnits[] = { -1.0f, -0.75f, -0.5f, -0.1f, 0.0f, 0.1f, 0.5f, 0.75f, 1.0f, 0.33f, -0.99f, 0.999f };
	static const float GNonZeros[] = { 1.0f, -1.0f, 0.5f, -0.5f, 2.5f, -2.5f, 3.75f, -7.25f, 100.0f, 0.3f, -0.7f, 7.0f };
	static const float GExponents[] = { -10.0f, -2.5f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 2.0f, 3.3f, 10.0f, 20.0f, -20.0f };
	static const float GAngles[] = { -6.0f, -3.14f, -1.5f, -0.5f, 0.0f, 0.5f, 1.0f, 1.5707f, 3.0f, 6.0f, 10.0f, -10.0f };
	static const float GTangents[] = { -1.2f, -0.7f, -0.3f, 0.0f, 0.3f, 0.7f, 1.2f, 0.1f, -0.1f, 1.0f };
	static const int32 GInts[] = { 0, 1, -1, 7, -13, 100000, MIN_int32, MAX_int32, 255, 42, -100000, 3 };
	static const int32 GShifts[] = { 0, 1, 2, 3, 5, 8, 13, 16, 24, 31 };
	static const uint32 GBools[] = { 0xFFFFFFFFu, 0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu };

	static const int32 GStrides[] = { 1, 3, 7, 5, 11 };
	static const int32 GOffsets[] = { 0, 0, 5, 2, 9 };

	template <typename T, int32 N>
	static T Pick(const T (&Set)[N], int32 Operand, int32 Instance)
	{
		const int32 Slot = Operand % UE_ARRAY_COUNT(GStrides);
		const int64 Index = ((int64)Instance * GStrides[Slot] + GOffsets[Slot] + Instance / N) % N;
		return Set[Index];
	}
}

uint32 MakeValue(EValueKind Kind, int32 Operand, int32 Instance)
{
	using namespace ValuesPrivate;
	switch (Kind)
	{
		case EValueKind::Float:    return AsBits(Pick(GFloats, Operand, Instance));
		case EValueKind::Positive: return AsBits(Pick(GPositives, Operand, Instance));
		case EValueKind::Unit:     return AsBits(Pick(GUnits, Operand, Instance));
		case EValueKind::NonZero:  return AsBits(Pick(GNonZeros, Operand, Instance));
		case EValueKind::Exponent: return AsBits(Pick(GExponents, Operand, Instance));
		case EValueKind::Angle:    return AsBits(Pick(GAngles, Operand, Instance));
		case EValueKind::Tangent:  return AsBits(Pick(GTangents, Operand, Instance));
		case EValueKind::Int:      return (uint32)Pick(GInts, Operand, Instance);
		case EValueKind::Shift:    return (uint32)Pick(GShifts, Operand, Instance);
		case EValueKind::Bool:     return Pick(GBools, Operand, Instance);
	}
	return 0;
}

TArray<uint32> MakeColumn(EValueKind Kind, int32 Operand, int32 NumInstances)
{
	TArray<uint32> Column;
	Column.SetNumUninitialized(NumInstances);
	for (int32 Instance = 0; Instance < NumInstances; ++Instance)
	{
		Column[Instance] = MakeValue(Kind, Operand, Instance);
	}
	return Column;
}

bool IsIntKind(EValueKind Kind)
{
	return Kind == EValueKind::Int || Kind == EValueKind::Shift || Kind == EValueKind::Bool;
}

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
