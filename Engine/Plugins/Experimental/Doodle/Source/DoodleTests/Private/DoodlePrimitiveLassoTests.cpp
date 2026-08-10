// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "DoodlePrimitiveTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Primitives/DoodleLasso.h"

namespace UE::Doodle
{
namespace Tests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosAddTest, "VirtualProduction.Doodle.Primitives.Lassos.Add", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosAddTest::RunTest(const FString& Parameters)
{
	bool bResult = true;

	FDoodleLassos Lassos;
	bResult &= TestArrayCounts(this, Lassos, 0);

	Lassos.AddLasso(MakeLasso(0));
	Lassos.AddLassos({ MakeLasso(1), MakeLasso(2) });

	bResult &= TestArrayCounts(this, Lassos, 3);
	bResult &= TestCompareWithKey(this, Lassos, Lassos.GetPrimitiveIds(),
		[](int32 Index)
		{
			return Index;
		});
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosRemoveTest, "VirtualProduction.Doodle.Primitives.Lassos.Remove", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosRemoveTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	FDoodleLassos Lassos;
	bResult &= TestArrayCounts(this, Lassos, 0);

	for (int32 Key = 0; Key < GetInitialCount(); ++Key)
	{
		Lassos.AddLasso(MakeLasso(Key));
	}

	const TArray<FGuid> OriginalIds(Lassos.GetPrimitiveIds());
	bResult &= TestArrayCounts(this, Lassos, GetInitialCount());
	bResult &= TestCompareWithKey(this, Lassos, OriginalIds,
		[](int32 Index)
		{
			return Index;
		});

	Lassos.Remove(GetIndicesToRemove());

	bResult &= TestArrayCounts(this, Lassos, GetRemoveSurvivingIndices().Num());
	bResult &= TestCompareWithKey(this, Lassos, OriginalIds,
		[RemainingIndices=GetRemoveSurvivingIndices()](int32 Index)
		{
			return RemainingIndices[Index];
		});
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleLassosAppendTest, "VirtualProduction.Doodle.Primitives.Lassos.Append", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleLassosAppendTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	FDoodleLassos Lassos;
	Lassos.AddLasso(MakeLasso(0));
	Lassos.AddLasso(MakeLasso(1));

	FDoodleLassos Other;
	Other.AddLasso(MakeLasso(2));
	Other.AddLasso(MakeLasso(3));

	bResult &= TestArrayCounts(this, Lassos, 2);
	bResult &= TestArrayCounts(this, Other, 2);

	Lassos.Append(MoveTemp(Other));

	bResult &= TestArrayCounts(this, Lassos, 4);
	bResult &= TestArrayCounts(this, Other, 0);

	int32 RunningStart = 0;
	for (int32 Index = 0; Index < Lassos.Num(); ++Index)
	{
		const TConstArrayView<FVector2f> Points = Lassos.GetPoints(Index);
		const int32 Key = Points.Num() > 0 ? ToKey(Points[0]) : Index;
		const FLasso Lasso = MakeLasso(Key);

		bResult &= TestEqual(*FString::Printf(TEXT("Appended lasso at %d keeps insertion order"), Index), Key, Index);
		bResult &= TestEqual(*FString::Printf(TEXT("Rebased point range start at %d"), Index), Lassos.GetPointRanges()[Index], RunningStart);
		bResult &= TestEqual(*FString::Printf(TEXT("Point count at %d matches key %d"), Index, Key), Points.Num(), Lasso.Points.Num());

		const int32 PointNum = FMath::Min(Points.Num(), Lasso.Points.Num());
		for (int32 PointIndex = 0; PointIndex < PointNum; ++PointIndex)
		{
			bResult &= TestEqual(*FString::Printf(TEXT("Point %d at %d matches key %d"), PointIndex, Index, Key), Points[PointIndex], Lasso.Points[PointIndex]);
		}

		bResult &= TestEqual(*FString::Printf(TEXT("BrushSize at %d matches key %d"), Index, Key), Lassos.GetBrushSizes()[Index], FromKey<float>(Key));
		bResult &= TestEqual(*FString::Printf(TEXT("DrawOrder at %d matches key %d"), Index, Key), Lassos.GetDrawOrders()[Index], FromKey<uint32>(Key));

		RunningStart += Points.Num();
	}
	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
