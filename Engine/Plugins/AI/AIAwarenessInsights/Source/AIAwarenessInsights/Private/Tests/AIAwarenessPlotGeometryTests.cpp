// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/AIAwarenessTestFixtures.h"
#include "ViewModels/AIAwarenessPlotGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGeometryCircleTest, "AIAwareness.Geometry.Circle", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGeometryCircleTest::RunTest(const FString& Parameters)
{
	const TArray<FVector2D> Points = UE::AIAwarenessInsights::MakeCirclePoints(FVector2D::ZeroVector, 100.0, 4);
	if (TestEqual(TEXT("Segments + 1 points"), Points.Num(), 5))
	{
		TestTrue(TEXT("Closed: first equals last"), Points[0].Equals(Points.Last(), 1e-6));
	}
	for (const FVector2D& Point : Points)
	{
		TestEqual(TEXT("Point on radius"), Point.Size(), 100.0, 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGeometryDashesTest, "AIAwareness.Geometry.DashesSplitLine", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGeometryDashesTest::RunTest(const FString& Parameters)
{
	const TArray<FVector2D> Line = { FVector2D(0.0, 0.0), FVector2D(100.0, 0.0) };
	TArray<TArray<FVector2D>> Dashes;
	UE::AIAwarenessInsights::ForEachDash(Line, 5, 0.5, [&Dashes](TArray<FVector2D>&& Dash) { Dashes.Add(MoveTemp(Dash)); });
	if (TestEqual(TEXT("Dash count"), Dashes.Num(), 5))
	{
		TestTrue(TEXT("First dash starts at the line start"), Dashes[0][0].Equals(FVector2D(0.0, 0.0), 1e-6));
		TestTrue(TEXT("First dash covers half its share"), Dashes[0].Last().Equals(FVector2D(10.0, 0.0), 1e-6));
		TestTrue(TEXT("Last dash starts at its share"), Dashes[4][0].Equals(FVector2D(80.0, 0.0), 1e-6));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessGeometryDashCountTest, "AIAwareness.Geometry.DashCountIndependentOfSize", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessGeometryDashCountTest::RunTest(const FString& Parameters)
{
	const TArray<FVector2D> Circle = UE::AIAwarenessInsights::MakeCirclePoints(FVector2D::ZeroVector, 100000.0);
	int32 DashCount = 0;
	int32 PointCount = 0;
	UE::AIAwarenessInsights::ForEachDash(Circle, 24, 0.5, [&DashCount, &PointCount](TArray<FVector2D>&& Dash)
	{
		++DashCount;
		PointCount += Dash.Num();
	});
	TestEqual(TEXT("Dash count"), DashCount, 24);
	TestTrue(TEXT("Dashes follow the circle's vertices"), PointCount >= 24 * 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
