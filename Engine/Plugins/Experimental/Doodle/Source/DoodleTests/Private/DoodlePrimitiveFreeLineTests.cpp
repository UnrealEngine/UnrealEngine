// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DoodlePrimitiveTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Primitives/DoodleFreeLine.h"

namespace UE::Doodle
{
namespace Tests
{
namespace Private
{
namespace
{

/** Whether the free line at the given index has no stroke scales */
bool IsAtBrushSize(const FDoodleFreeLines& InFreeLines, int32 InIndex)
{
	return InFreeLines.GetStrokeScales(InIndex).IsEmpty();
}

} // Anonymous namespace
} // Private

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

	// Points added without stroke scales are at the brush size
	FFreeLine FreeLineWithoutStrokeScales = MakeFreeLine(4);
	FreeLineWithoutStrokeScales.Stroke.Scales.Empty();
	const int32 IndexWithoutStrokeScales = FreeLines.AddFreeLine(MoveTemp(FreeLineWithoutStrokeScales));

	bResult &= TestArrayCounts(this, FreeLines, 4);
	bResult &= TestTrue(TEXT("Free line added without stroke scales is at its brush size"), Private::IsAtBrushSize(FreeLines, IndexWithoutStrokeScales));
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

	TArray<FGuid> ExpectedIds(FreeLines.GetPrimitiveIds());
	ExpectedIds.Append(Other.GetPrimitiveIds());

	FreeLines.Append(MoveTemp(Other));

	const bool bCountMatches = TestArrayCounts(this, FreeLines, ExpectedIds.Num());
	bResult &= bCountMatches;
	bResult &= TestArrayCounts(this, Other, 0);

	// The IDs are compared by index, so a wrong count would read past them
	if (bCountMatches)
	{
		bResult &= TestCompareWithKey(this, FreeLines, ExpectedIds,
			[](int32 Index)
			{
				return Index;
			});
	}
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesSetPointsTest, "VirtualProduction.Doodle.Primitives.FreeLines.SetPoints", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesSetPointsTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLines({ MakeFreeLine(0), MakeFreeLine(1), MakeFreeLine(2) });

	// The free line in the middle starts at its brush size throughout, between two with stroke scales
	const TArray<FVector2f> NewPoints = { FVector2f(1.f, 2.f), FVector2f(3.f, 4.f), FVector2f(5.f, 6.f) };
	const TArray<float> NewStrokeScales = { 0.25f, 0.5f, 0.75f };

	FreeLines.SetPoints(1, NewPoints, NewStrokeScales);
	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestTrue(TEXT("Set points replace the points of the free line"), TArray<FVector2f>(FreeLines.GetPoints(1)) == NewPoints);
	bResult &= TestTrue(TEXT("Set stroke scales replace the stroke scales of the free line"), TArray<float>(FreeLines.GetStrokeScales(1)) == NewStrokeScales);

	FreeLines.SetPoints(1, NewPoints);
	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestTrue(TEXT("Points set without stroke scales are at the brush size"), Private::IsAtBrushSize(FreeLines, 1));

	// Setting the original back restores every free line
	const FFreeLine OriginalFreeLine = MakeFreeLine(1);
	FreeLines.SetPoints(1, OriginalFreeLine.Stroke.Points, OriginalFreeLine.Stroke.Scales, OriginalFreeLine.Stroke.Opacities);
	bResult &= TestCompareWithKey(this, FreeLines, FreeLines.GetPrimitiveIds(),
		[](int32 Index)
		{
			return Index;
		});

	// Setting a free line's own points, scales and opacities leaves it unchanged
	FreeLines.SetPoints(0, FreeLines.GetPoints(0), FreeLines.GetStrokeScales(0), FreeLines.GetStrokeOpacities(0));
	bResult &= TestCompareWithKey(this, FreeLines, FreeLines.GetPrimitiveIds(),
		[](int32 Index)
		{
			return Index;
		});
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesAddPointTest, "VirtualProduction.Doodle.Primitives.FreeLines.AddPoint", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesAddPointTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	// The free line in the middle is at its brush size throughout, between two with stroke scales
	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLines({ MakeFreeLine(0), MakeFreeLine(1), MakeFreeLine(2) });
	const int32 PointCount = FreeLines.GetPoints(1).Num();

	FreeLines.AddPoint(1, FVector2f(7.f, 8.f));
	FreeLines.AddPoint(1, FVector2f(9.f, 10.f), 1.f);
	bResult &= TestEqual(TEXT("Added points append to the free line"), FreeLines.GetPoints(1).Num(), PointCount + 2);
	bResult &= TestTrue(TEXT("Points added at the brush size keep the free line without stroke scales"), Private::IsAtBrushSize(FreeLines, 1));

	FreeLines.AddPoint(1, FVector2f(11.f, 12.f), 2.f);
	const TConstArrayView<float> StrokeScales = FreeLines.GetStrokeScales(1);
	if (TestEqual(TEXT("A point at another scale gives the free line a stroke scale per point"), StrokeScales.Num(), PointCount + 3))
	{
		bool bEarlierPointsAtBrushSize = true;
		for (int32 PointIndex = 0; PointIndex < PointCount + 2; ++PointIndex)
		{
			bEarlierPointsAtBrushSize &= StrokeScales[PointIndex] == 1.f;
		}
		bResult &= TestTrue(TEXT("The points before it stay at the brush size"), bEarlierPointsAtBrushSize);
		bResult &= TestEqual(TEXT("The point keeps its stroke scale"), StrokeScales.Last(), 2.f);
	}
	else
	{
		bResult = false;
	}

	FreeLines.AddPoint(0, FVector2f(13.f, 14.f));
	const TConstArrayView<float> FirstStrokeScales = FreeLines.GetStrokeScales(0);
	if (TestFalse(TEXT("A free line with stroke scales keeps them as a point is added"), FirstStrokeScales.IsEmpty()))
	{
		bResult &= TestEqual(TEXT("A point added to a free line with stroke scales without one is at the brush size"), FirstStrokeScales.Last(), 1.f);
	}
	else
	{
		bResult = false;
	}

	// The free line past both kept its points and stroke scales
	const FFreeLine LastFreeLine = MakeFreeLine(2);
	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestTrue(TEXT("The free line past both keeps its points"), TArray<FVector2f>(FreeLines.GetPoints(2)) == LastFreeLine.Stroke.Points);
	bResult &= TestTrue(TEXT("The free line past both keeps its stroke scales"), TArray<float>(FreeLines.GetStrokeScales(2)) == LastFreeLine.Stroke.Scales);
	return bResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodleFreeLinesStrokeOpacitiesTest, "VirtualProduction.Doodle.Primitives.FreeLines.StrokeOpacities", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodleFreeLinesStrokeOpacitiesTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	// Key 1 makes a free line without scales or opacities. Keys 2 and 4 make ones with scales only, and key 3 makes one with opacities only.
	FDoodleFreeLines FreeLines;
	FreeLines.AddFreeLines({ MakeFreeLine(1), MakeFreeLine(2) });
	bResult &= TestTrue(TEXT("Free lines without stroke opacities have none"), FreeLines.GetAllStrokeOpacities().IsEmpty());

	FreeLines.AddFreeLine(MakeFreeLine(3));
	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestTrue(TEXT("A free line without stroke scales or opacities stays without them"), FreeLines.GetStrokeScales(0).IsEmpty() && FreeLines.GetStrokeOpacities(0).IsEmpty());
	bResult &= TestTrue(TEXT("A free line with stroke scales is at full opacity once another free line has stroke opacities"), TArray<float>(FreeLines.GetStrokeOpacities(1)) == GetPointValuesOrOnes({}, FreeLines.GetPoints(1).Num()));
	bResult &= TestTrue(TEXT("A free line with stroke opacities keeps them"), TArray<float>(FreeLines.GetStrokeOpacities(2)) == MakeFreeLine(3).Stroke.Opacities);
	bResult &= TestTrue(TEXT("A free line with stroke opacities only is at its brush size"), TArray<float>(FreeLines.GetStrokeScales(2)) == GetPointValuesOrOnes({}, FreeLines.GetPoints(2).Num()));

	const TArray<FVector2f> NewPoints = { FVector2f(1.f, 2.f), FVector2f(3.f, 4.f), FVector2f(5.f, 6.f) };
	const TArray<float> OpaqueStrokeOpacities = { 1.f, 1.f, 1.f };
	const TArray<float> NewStrokeOpacities = { 0.25f, 0.5f, 0.75f };

	FreeLines.SetPoints(0, NewPoints, {}, OpaqueStrokeOpacities);
	bResult &= TestTrue(TEXT("Stroke opacities all at 1 are kept as none"), FreeLines.GetStrokeScales(0).IsEmpty() && FreeLines.GetStrokeOpacities(0).IsEmpty());

	FreeLines.SetPoints(0, NewPoints, {}, NewStrokeOpacities);
	bResult &= TestTrue(TEXT("Set stroke opacities replace the stroke opacities of the free line"), TArray<float>(FreeLines.GetStrokeOpacities(0)) == NewStrokeOpacities);
	bResult &= TestTrue(TEXT("Set stroke opacities leave the free line at its brush size"), TArray<float>(FreeLines.GetStrokeScales(0)) == GetPointValuesOrOnes({}, NewPoints.Num()));
	bResult &= TestTrue(TEXT("The free line past it keeps its stroke opacities"), TArray<float>(FreeLines.GetStrokeOpacities(2)) == MakeFreeLine(3).Stroke.Opacities);

	const int32 PointCount = FreeLines.GetPoints(1).Num();
	FreeLines.AddPoint(1, FVector2f(7.f, 8.f), {}, 0.5f);
	const TConstArrayView<float> StrokeOpacities = FreeLines.GetStrokeOpacities(1);
	if (TestEqual(TEXT("A point added to a free line keeps a stroke opacity per point"), StrokeOpacities.Num(), PointCount + 1))
	{
		bool bEarlierPointsAtFullOpacity = true;
		for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
		{
			bEarlierPointsAtFullOpacity &= StrokeOpacities[PointIndex] == 1.f;
		}
		bResult &= TestTrue(TEXT("The points before it stay at full opacity"), bEarlierPointsAtFullOpacity);
		bResult &= TestEqual(TEXT("The point keeps its stroke opacity"), StrokeOpacities.Last(), 0.5f);
	}
	else
	{
		bResult = false;
	}

	FDoodleFreeLines Other;
	Other.AddFreeLine(MakeFreeLine(4));
	FreeLines.Append(MoveTemp(Other));
	bResult &= TestArrayCounts(this, FreeLines, 4);
	bResult &= TestTrue(TEXT("A free line appended without stroke opacities is at full opacity"), TArray<float>(FreeLines.GetStrokeOpacities(3)) == GetPointValuesOrOnes({}, FreeLines.GetPoints(3).Num()));

	const int32 RemovedIndices[] = { 0 };
	FreeLines.Remove(RemovedIndices);
	bResult &= TestArrayCounts(this, FreeLines, 3);
	bResult &= TestTrue(TEXT("Removing a free line keeps the stroke opacities of the free lines after it"), TArray<float>(FreeLines.GetStrokeOpacities(1)) == MakeFreeLine(3).Stroke.Opacities);

	FDoodleFreeLines PlainFreeLines;
	PlainFreeLines.AddFreeLine(MakeFreeLine(4));
	PlainFreeLines.Append(MoveTemp(FreeLines));
	bResult &= TestArrayCounts(this, PlainFreeLines, 4);
	bResult &= TestTrue(TEXT("Free lines without stroke opacities are at full opacity once free lines with them are appended"), TArray<float>(PlainFreeLines.GetStrokeOpacities(0)) == GetPointValuesOrOnes({}, PlainFreeLines.GetPoints(0).Num()));
	bResult &= TestTrue(TEXT("Appended free lines keep their stroke opacities"), TArray<float>(PlainFreeLines.GetStrokeOpacities(2)) == MakeFreeLine(3).Stroke.Opacities);
	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
