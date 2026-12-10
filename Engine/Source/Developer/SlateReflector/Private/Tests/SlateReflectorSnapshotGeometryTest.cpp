// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Layout/ArrangedWidget.h"
#include "Layout/Geometry.h"
#include "Models/NavigationSimulationNode.h"
#include "Models/WidgetReflectorNode.h"
#include "Widgets/Layout/SSpacer.h"

namespace UE::SlateReflector::Test::SnapshotGeometry
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::EngineFilter;

	/** A child geometry with a scaled parent and a rotated render transform around its center, as a widget in a rotated panel has. */
	FGeometry MakeRotatedGeometry()
	{
		const FGeometry Parent = FGeometry::MakeRoot(FVector2f(400.f, 300.f), FSlateLayoutTransform(2.f, FVector2f(10.f, 20.f)));
		return Parent.MakeChild(FVector2f(50.f, 40.f), FSlateLayoutTransform(FVector2f(5.f, 6.f)), FSlateRenderTransform(TQuat2<float>(0.5f)),
			FVector2f(0.5f, 0.5f));
	}

	/** A geometry whose layout scale is so small that its inverse overflows when combined with its translation. */
	FGeometry MakeNearlyZeroScaleGeometry()
	{
		return FGeometry::MakeRoot(FVector2f(400.f, 300.f), FSlateLayoutTransform(1.e-38f, FVector2f(10.f, 20.f)));
	}

	bool IsFinite(const FVector2f& Point)
	{
		return FMath::IsFinite(Point.X) && FMath::IsFinite(Point.Y);
	}

	/** Compares both accumulated transforms through the points they map, as the reflector draws the widget with them. */
	void TestSameTransforms(FAutomationTestBase& Test, const TCHAR* What, const FGeometry& Expected, const FGeometry& Actual)
	{
		for (const FVector2f& LocalPoint : { FVector2f(0.f, 0.f), FVector2f(50.f, 0.f), FVector2f(0.f, 40.f), FVector2f(50.f, 40.f) })
		{
			const FVector2f ExpectedLayout = Expected.GetAccumulatedLayoutTransform().TransformPoint(LocalPoint);
			const FVector2f ActualLayout = Actual.GetAccumulatedLayoutTransform().TransformPoint(LocalPoint);
			Test.TestTrue(*FString::Printf(TEXT("%s: the layout transform maps %s to %s (got %s)"), What, *LocalPoint.ToString(),
				*ExpectedLayout.ToString(), *ActualLayout.ToString()), ExpectedLayout.Equals(ActualLayout, 0.01f));

			const FVector2f ExpectedRender = Expected.GetAccumulatedRenderTransform().TransformPoint(LocalPoint);
			const FVector2f ActualRender = Actual.GetAccumulatedRenderTransform().TransformPoint(LocalPoint);
			Test.TestTrue(*FString::Printf(TEXT("%s: the render transform maps %s to %s (got %s)"), What, *LocalPoint.ToString(),
				*ExpectedRender.ToString(), *ActualRender.ToString()), ExpectedRender.Equals(ActualRender, 0.01f));
		}
	}

	FGeometry RoundTripThroughSnapshotNode(const FGeometry& Geometry)
	{
		const TSharedRef<FSnapshotWidgetReflectorNode> Node = FSnapshotWidgetReflectorNode::Create(FArrangedWidget(SNew(SSpacer), Geometry));
		return FSnapshotWidgetReflectorNode::FromJson(FSnapshotWidgetReflectorNode::ToJson(Node))->GetGeometry();
	}

	TOptional<FGeometry> RoundTripThroughNavigationNode(const FGeometry& Geometry)
	{
		FNavigationSimulationWidgetNode Node;
		Node.NodeType = ENavigationSimulationNodeType::Snapshot;
		Node.NavigationSource.WidgetPtr = 1;
		Node.NavigationSource.WidgetTypeAndShortName = INVTEXT("SSpacer");
		Node.NavigationSource.WidgetGeometry = Geometry;
		Node.NavigationSource.bHasGeometry = true;
		const FNavigationSimulationWidgetNodePtr Loaded = FNavigationSimulationWidgetNode::FromJson(FNavigationSimulationWidgetNode::ToJson(Node));
		return Loaded.IsValid() ? TOptional<FGeometry>(Loaded->NavigationSource.WidgetGeometry) : TOptional<FGeometry>();
	}
}

// A widget reflector snapshot saved to a file and loaded back draws its widgets where they were:
// the loaded geometry keeps the saved accumulated render transform, and a layout scale that cannot be inverted gives a finite geometry.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateReflectorSnapshotGeometryRoundTripTest,
	"SlateReflector.Snapshot.GeometryRoundTripKeepsTransforms",
	UE::SlateReflector::Test::SnapshotGeometry::TestFlags)
bool FSlateReflectorSnapshotGeometryRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::SlateReflector::Test::SnapshotGeometry;

	const FGeometry Rotated = MakeRotatedGeometry();
	TestSameTransforms(*this, TEXT("Widget snapshot"), Rotated, RoundTripThroughSnapshotNode(Rotated));

	const FGeometry Degenerate = MakeNearlyZeroScaleGeometry();
	const FGeometry LoadedDegenerate = RoundTripThroughSnapshotNode(Degenerate);
	TestTrue(TEXT("Widget snapshot with a nearly zero layout scale: the render transform is finite"),
		IsFinite(LoadedDegenerate.GetAccumulatedRenderTransform().TransformPoint(FVector2f(50.f, 40.f))));
	return true;
}

// The navigation simulation saved in a snapshot restores its widget geometry the same way.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateReflectorNavigationSimulationGeometryRoundTripTest,
	"SlateReflector.NavigationSimulation.GeometryRoundTripKeepsTransforms",
	UE::SlateReflector::Test::SnapshotGeometry::TestFlags)
bool FSlateReflectorNavigationSimulationGeometryRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::SlateReflector::Test::SnapshotGeometry;

	const FGeometry Rotated = MakeRotatedGeometry();
	const TOptional<FGeometry> LoadedRotated = RoundTripThroughNavigationNode(Rotated);
	if (TestTrue(TEXT("The navigation node loads back"), LoadedRotated.IsSet()))
	{
		TestSameTransforms(*this, TEXT("Navigation simulation"), Rotated, LoadedRotated.GetValue());
	}

	const TOptional<FGeometry> LoadedDegenerate = RoundTripThroughNavigationNode(MakeNearlyZeroScaleGeometry());
	if (TestTrue(TEXT("The navigation node with a nearly zero layout scale loads back"), LoadedDegenerate.IsSet()))
	{
		TestTrue(TEXT("Navigation simulation with a nearly zero layout scale: the render transform is finite"),
			IsFinite(LoadedDegenerate->GetAccumulatedRenderTransform().TransformPoint(FVector2f(50.f, 40.f))));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
