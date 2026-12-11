// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ColorGradientStopLayout.h"

namespace UE::ColorGradientEditor::Tests
{
	static constexpr double TestBarWidth = 390.0;

	struct FTestStop
	{
		const TCHAR* Name;
		int32 Row;
		double Time;
	};

	/** Runs the layout on stops given by time and returns the drawn center X of each one. */
	static TArray<double> LayoutCenters(const TArray<FTestStop>& TestStops, const TCHAR* SelectedName)
	{
		TArray<FStopLayoutInput> Inputs;
		int32 SelectedIndex = INDEX_NONE;
		for (int32 Index = 0; Index < TestStops.Num(); ++Index)
		{
			Inputs.Add({ TestStops[Index].Row, TestStops[Index].Time * TestBarWidth, Index });
			if (FCString::Strcmp(TestStops[Index].Name, SelectedName) == 0)
			{
				SelectedIndex = Index;
			}
		}

		const TArray<FStopLayoutResult> Results = LayoutStopMarkers(Inputs, SelectedIndex, TestBarWidth);

		TArray<double> Centers;
		for (int32 Index = 0; Index < Inputs.Num(); ++Index)
		{
			Centers.Add(Inputs[Index].X + Results[Index].Dx);
		}
		return Centers;
	}

	static bool IsOnBar(double CenterX)
	{
		return CenterX >= StopLayoutHalfWidth - 1e-9 && CenterX <= TestBarWidth - StopLayoutHalfWidth + 1e-9;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FColorGradientStopLayoutTest, "Editor.ColorGradientEditor.StopLayout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FColorGradientStopLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::ColorGradientEditor;
	using namespace UE::ColorGradientEditor::Tests;

	const TArray<FTestStop> BaseStops =
	{
		{ TEXT("u1"), 0, 0.0 }, { TEXT("u2"), 0, 0.0 }, { TEXT("u3"), 0, 0.490488 }, { TEXT("u4"), 0, 1.0 }, { TEXT("u5"), 0, 1.0 },
		{ TEXT("l1"), 1, 0.0 }, { TEXT("l2"), 1, 0.0 }, { TEXT("l3"), 1, 1.0 },
	};

	// 1. Selected blue stop at 0: the white stop (same time, earlier in the list) cannot go left, so it goes right and stays on the bar.
	{
		const TArray<double> X = LayoutCenters(BaseStops, TEXT("u2"));
		TestEqual(TEXT("Selected stop stays on its time"), X[1], 0.0);
		TestTrue(TEXT("Stop at the same time moves to the right of the selected stop"), X[0] > X[1]);
		TestTrue(TEXT("Shifted stop stays on the bar"), IsOnBar(X[0]));
	}

	// 2. Selected stop at 0.49 with neighbors at 0.47, 0.5, 0.51: lower on the left, higher on the right, ascending.
	{
		const TArray<FTestStop> Stops = { { TEXT("a"), 0, 0.47 }, { TEXT("b"), 0, 0.49 }, { TEXT("c"), 0, 0.5 }, { TEXT("d"), 0, 0.51 } };
		const TArray<double> X = LayoutCenters(Stops, TEXT("b"));
		TestTrue(TEXT("Lower value is on the left"), X[0] < X[1]);
		TestTrue(TEXT("Higher value is on the right"), X[2] > X[1]);
		TestTrue(TEXT("Higher values stay in order"), X[3] > X[2]);
		TestTrue(TEXT("Nearest shifted stop clears the selected marker"), FMath::Abs(X[2] - X[1]) >= 12.5);
	}

	// 3. 0.99999 and 1.0 with the selection elsewhere: the lower value is left of the higher one whatever the list order.
	for (const TPair<double, double>& Pair : { TPair<double, double>(1.0, 0.99999), TPair<double, double>(0.99999, 1.0) })
	{
		const TArray<FTestStop> Stops = { { TEXT("x"), 0, Pair.Key }, { TEXT("y"), 0, Pair.Value }, { TEXT("far"), 0, 0.3 } };
		const TArray<double> X = LayoutCenters(Stops, TEXT("far"));
		const int32 Lower = Pair.Key < Pair.Value ? 0 : 1;
		const int32 Higher = 1 - Lower;
		TestTrue(TEXT("Lower value must be on the left"), X[Lower] < X[Higher]);
	}

	// 4. Selecting 1.0 puts 0.99999 on its left (normal order). Selecting 0.99999 pushes 1.0 left, on the bar (end exception).
	{
		const TArray<FTestStop> Stops = { { TEXT("x"), 0, 0.99999 }, { TEXT("y"), 0, 1.0 } };

		TArray<double> X = LayoutCenters(Stops, TEXT("y"));
		TestTrue(TEXT("0.99999 is left of the selected 1.0"), X[0] < X[1]);
		TestTrue(TEXT("0.99999 stays on the bar"), IsOnBar(X[0]));

		X = LayoutCenters(Stops, TEXT("x"));
		TestTrue(TEXT("1.0 moves left of the selected 0.99999"), X[1] < X[0]);
		TestTrue(TEXT("1.0 stays on the bar"), IsOnBar(X[1]));
	}

	// 5. Six stops on one time: nothing leaves the bar.
	{
		TArray<FTestStop> Stops;
		const TCHAR* Names[] = { TEXT("s0"), TEXT("s1"), TEXT("s2"), TEXT("s3"), TEXT("s4"), TEXT("s5") };
		for (const TCHAR* Name : Names)
		{
			Stops.Add({ Name, 0, 0.49 });
		}

		const TArray<double> X = LayoutCenters(Stops, TEXT("s2"));
		for (int32 Index = 0; Index < X.Num(); ++Index)
		{
			if (Index != 2)
			{
				TestTrue(FString::Printf(TEXT("%s stays on the bar"), Names[Index]), IsOnBar(X[Index]));
			}
		}
	}

	// 6. The selected stop is always drawn on top.
	{
		TArray<FStopLayoutInput> Inputs = { { 0, 100.0, 0 }, { 0, 100.0, 1 }, { 0, 101.0, 2 } };
		const TArray<FStopLayoutResult> Results = LayoutStopMarkers(Inputs, 1, TestBarWidth);
		TestEqual(TEXT("Selected stop has the top draw order"), Results[1].Z, StopLayoutSelectedZ);
		TestTrue(TEXT("Other stops are below it"), Results[0].Z < StopLayoutSelectedZ && Results[2].Z < StopLayoutSelectedZ);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
