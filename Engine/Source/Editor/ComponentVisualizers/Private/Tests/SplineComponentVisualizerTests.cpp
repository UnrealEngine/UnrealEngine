// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "SplineComponentVisualizer.h"
#include "Components/SplineComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::ComponentVisualizers::Private::SplineComponentVisualizerTests
{
	/** Edits a standalone spline component, so FindNearest can be tested without a world, an owning actor or the editor's selection. */
	class FTestSplineComponentVisualizer : public FSplineComponentVisualizer
	{
	public:
		using FSplineComponentVisualizer::FindNearest;

		virtual USplineComponent* GetEditedSplineComponent() const override
		{
			return EditedSplineComponent;
		}

		USplineComponent* EditedSplineComponent = nullptr;
	};

	/**
	 * Destroying a spline visualizer unregisters FSplineComponentVisualizerCommands, which the editor's own spline visualizers still use,
	 * so the test visualizer lives for the rest of the session instead of being destroyed when the test ends.
	 */
	FTestSplineComponentVisualizer& GetTestVisualizer()
	{
		static TSharedRef<FTestSplineComponentVisualizer> Visualizer = MakeShared<FTestSplineComponentVisualizer>();
		return *Visualizer;
	}

	/** Builds a straight, linear spline from local (0,0,0) to local (1000,0,0) with the given component transform. */
	TStrongObjectPtr<USplineComponent> MakeStraightSpline(const FTransform& ComponentTransform)
	{
		TStrongObjectPtr<USplineComponent> Spline(NewObject<USplineComponent>(GetTransientPackage()));
		Spline->ClearSplinePoints(/*bUpdateSpline*/ false);
		Spline->AddSplinePoint(FVector(0.0, 0.0, 0.0), ESplineCoordinateSpace::Local, /*bUpdateSpline*/ false);
		Spline->AddSplinePoint(FVector(1000.0, 0.0, 0.0), ESplineCoordinateSpace::Local, /*bUpdateSpline*/ false);
		Spline->SetSplinePointType(0, ESplinePointType::Linear, /*bUpdateSpline*/ false);
		Spline->SetSplinePointType(1, ESplinePointType::Linear, /*bUpdateSpline*/ false);
		Spline->UpdateSpline();
		Spline->SetWorldTransform(ComponentTransform);
		return Spline;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSplineComponentVisualizerFindNearestTest,
	"Editor.ComponentVisualizers.SplineComponentVisualizer.FindNearest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSplineComponentVisualizerFindNearestTest::RunTest(const FString& Parameters)
{
	using namespace UE::ComponentVisualizers::Private::SplineComponentVisualizerTests;

	FTestSplineComponentVisualizer& Visualizer = GetTestVisualizer();
	ON_SCOPE_EXIT{ Visualizer.EditedSplineComponent = nullptr; };

	auto TestMidpoint = [this, &Visualizer](const TCHAR* CaseName, const FTransform& ComponentTransform)
	{
		TStrongObjectPtr<USplineComponent> Spline = MakeStraightSpline(ComponentTransform);
		if (!TestTrue(FString::Printf(TEXT("%s: component transform was applied"), CaseName), Spline->GetComponentTransform().Equals(ComponentTransform)))
		{
			return;
		}

		Visualizer.EditedSplineComponent = Spline.Get();

		// FindNearest takes a position in the spline component's local space, as SplitSegment and UpdateSplitSegment pass it.
		FVector SplinePos;
		FVector SplineTangent;
		const float InputKey = Visualizer.FindNearest(FVector(500.0, 0.0, 0.0), /*InSegmentStartIndex*/ 0, SplinePos, SplineTangent);

		TestNearlyEqual(FString::Printf(TEXT("%s: input key at the segment midpoint"), CaseName), InputKey, 0.5f, 0.01f);
		TestTrue(FString::Printf(TEXT("%s: nearest position is the local midpoint"), CaseName), SplinePos.Equals(FVector(500.0, 0.0, 0.0), 1.0));
	};

	// An identity transform hides the local/world mix-up, so it passes either way
	TestMidpoint(TEXT("Identity transform"), FTransform::Identity);

	// A translated, rotated and scaled component catches a local position being treated as a world position (UE-378101)
	TestMidpoint(TEXT("Translated, rotated and scaled"), FTransform(FRotator(0.0, 90.0, 0.0), FVector(5000.0, 2000.0, 300.0), FVector(2.0)));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
