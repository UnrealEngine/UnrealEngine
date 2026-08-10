// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "DoodlePrimitiveTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Primitives/DoodleFreeLine.h"

namespace UE::Doodle
{
namespace Tests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesAddTest, "VirtualProduction.Doodle.Primitives.FreeLines.Add", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesAddTest::RunTest(const FString& Parameters)
{
	bool bResult = true;

	FDoodleFreeLines FreeLines;
	bResult &= TestArrayCounts(this, FreeLines, 0);

	FreeLines.AddFreeLine(MakeFreeLine(0));
	FreeLines.AddFreeLines({ MakeFreeLine(1), MakeFreeLine(2) });

	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestCompareWithKey(this, FreeLines, FreeLines.GetPrimitiveIds(),
		[](int32 Index)
		{
			return Index;
		});
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesRemoveTest, "VirtualProduction.Doodle.Primitives.FreeLines.Remove", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesRemoveTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	FDoodleFreeLines FreeLines;
	bResult &= TestArrayCounts(this, FreeLines, 0);

	for (int32 Key = 0; Key < GetInitialCount(); ++Key)
	{
		FreeLines.AddFreeLine(MakeFreeLine(Key));
	}

	const TArray<FGuid> OriginalIds(FreeLines.GetPrimitiveIds());
	bResult &= TestArrayCounts(this, FreeLines, GetInitialCount());
	bResult &= TestCompareWithKey(this, FreeLines, OriginalIds,
		[](int32 Index)
		{
			return Index;
		});

	FreeLines.Remove(GetIndicesToRemove());

	bResult &= TestArrayCounts(this, FreeLines, GetRemoveSurvivingIndices().Num());
	bResult &= TestCompareWithKey(this, FreeLines, OriginalIds,
		[RemainingIndices=GetRemoveSurvivingIndices()](int32 Index)
		{
			return RemainingIndices[Index];
		});
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesAppendTest, "VirtualProduction.Doodle.Primitives.FreeLines.Append", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesAppendTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLine(MakeFreeLine(0));
	FreeLines.AddFreeLine(MakeFreeLine(1));

	FDoodleFreeLines Other;
	Other.AddFreeLine(MakeFreeLine(2));
	Other.AddFreeLine(MakeFreeLine(3));

	bResult &= TestArrayCounts(this, FreeLines, 2);
	bResult &= TestArrayCounts(this, Other, 2);

	FreeLines.Append(MoveTemp(Other));

	bResult &= TestArrayCounts(this, FreeLines, 4);
	bResult &= TestArrayCounts(this, Other, 0);

	int32 RunningStart = 0;
	for (int32 Index = 0; Index < FreeLines.Num(); ++Index)
	{
		const TConstArrayView<FVector2f> Points = FreeLines.GetPoints(Index);
		const int32 Key = Points.Num() > 0 ? ToKey(Points[0]) : Index;
		const FFreeLine FreeLine = MakeFreeLine(Key);

		bResult &= TestEqual(*FString::Printf(TEXT("Appended free line at %d keeps insertion order"), Index), Key, Index);
		bResult &= TestEqual(*FString::Printf(TEXT("Rebased point range start at %d"), Index), FreeLines.GetPointRanges()[Index], RunningStart);
		bResult &= TestEqual(*FString::Printf(TEXT("Point count at %d matches key %d"), Index, Key), Points.Num(), FreeLine.Points.Num());

		const int32 PointNum = FMath::Min(Points.Num(), FreeLine.Points.Num());
		for (int32 PointIndex = 0; PointIndex < PointNum; ++PointIndex)
		{
			bResult &= TestEqual(*FString::Printf(TEXT("Point %d at %d matches key %d"), PointIndex, Index, Key), Points[PointIndex], FreeLine.Points[PointIndex]);
		}

		bResult &= TestEqual(*FString::Printf(TEXT("BrushSize at %d matches key %d"), Index, Key), FreeLines.GetBrushSizes()[Index], FromKey<float>(Key));
		bResult &= TestEqual(*FString::Printf(TEXT("DrawOrder at %d matches key %d"), Index, Key), FreeLines.GetDrawOrders()[Index], FromKey<uint32>(Key));

		RunningStart += Points.Num();
	}
	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
