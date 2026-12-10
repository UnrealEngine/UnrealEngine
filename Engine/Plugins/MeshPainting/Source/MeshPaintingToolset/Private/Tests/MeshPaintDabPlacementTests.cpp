// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "MeshPaintDabPlacement.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingToolset::Tests
{
	/** Hits along the X axis. A negative value stands for a ray that missed. */
	static TArray<FMeshPaintTraceHit> MakeHits(TConstArrayView<double> InXs, FVector const& InNormal = FVector::UpVector)
	{
		TArray<FMeshPaintTraceHit> Hits;
		for (const double X : InXs)
		{
			FMeshPaintTraceHit& Hit = Hits.AddDefaulted_GetRef();
			Hit.bHit = X >= 0.0;
			Hit.Location = FVector(X, 0.0, 0.0);
			Hit.Normal = InNormal;
		}
		return Hits;
	}

	static TArray<double> XsOf(TConstArrayView<FMeshPaintDab> InDabs)
	{
		TArray<double> Xs;
		for (FMeshPaintDab const& Dab : InDabs)
		{
			Xs.Add(Dab.Location.X);
		}
		return Xs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintDabPlacementTest, "Editor.MeshPainting.Toolset.DabPlacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintDabPlacementTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;

	const FMeshPaintDabOrientation Orientation;

	TestEqual(TEXT("Steps for a short move"), ComputeNumTraceSteps(1.0, 10.0, 40.0), 1);
	TestEqual(TEXT("Steps for a long move"), ComputeNumTraceSteps(100.0, 10.0, 40.0), 20);
	TestEqual(TEXT("No move still traces the new position"), ComputeNumTraceSteps(0.0, 10.0, 40.0), 1);
	TestTrue(TEXT("A zero spacing does not divide by zero"), ComputeNumTraceSteps(100.0, 0.0, 40.0) > 0);
	// A long move with a small brush: 256 rays would be 39 units apart, ten times the brush radius, and leave a dotted stroke.
	TestEqual(TEXT("A long move with a small brush gets a ray per radius"), ComputeNumTraceSteps(10000.0, 1.0, 4.0), 2500);
	TestTrue(TEXT("A zero radius does not divide by zero"), ComputeNumTraceSteps(10000.0, 1.0, 0.0) > 0);

	// A stroke that curves around its last dab. No hit is a spacing away from that dab in a straight line, but the cursor
	// travels well over two spacings.
	{
		const FVector CurvePoints[] = { FVector(0.0, 0.0, 0.0), FVector(6.0, 0.0, 0.0), FVector(6.0, 6.0, 0.0), FVector(0.0, 6.0, 0.0), FVector(0.0, 1.0, 0.0) };
		TArray<FMeshPaintTraceHit> CurveHits;
		for (FVector const& Point : CurvePoints)
		{
			FMeshPaintTraceHit& Hit = CurveHits.AddDefaulted_GetRef();
			Hit.bHit = true;
			Hit.Location = Point;
			Hit.Normal = FVector::UpVector;
		}

		FMeshPaintDabPlacer CurvePlacer;
		TArray<FMeshPaintDab> CurveDabs;
		CurvePlacer.AddHits(CurveHits, 10.0, false, Orientation, CurveDabs);
		TestEqual(TEXT("Dabs follow the distance travelled along a curved stroke"), CurveDabs.Num(), 3);
		if (CurveDabs.Num() == 3)
		{
			TestEqual(TEXT("Second dab of the curve"), CurveDabs[1].Location, FVector(6.0, 6.0, 0.0));
			TestEqual(TEXT("Third dab of the curve"), CurveDabs[2].Location, FVector(0.0, 1.0, 0.0));
		}
	}

	const double Spacing = 10.0;

	{
		TArray<double> Xs;
		for (int32 Index = 0; Index <= 20; ++Index)
		{
			Xs.Add(2.0 * Index);
		}

		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits(Xs), Spacing, false, Orientation, Dabs);
		TestEqual(TEXT("Dabs are a spacing apart"), Dabs.Num(), 5);
		TestTrue(TEXT("Dabs are at the hits a spacing apart"), Tests::XsOf(Dabs) == TArray<double>({ 0.0, 10.0, 20.0, 30.0, 40.0 }));

		// The next tick of the same drag.
		TArray<FMeshPaintDab> NewDabs;
		Placer.AddHits(Tests::MakeHits({ 44.0, 52.0 }), Spacing, false, Orientation, NewDabs);
		TestTrue(TEXT("Runs continue across calls"), Tests::XsOf(NewDabs) == TArray<double>({ 52.0 }));

		Placer.Reset();
		TArray<FMeshPaintDab> DabsAfterReset;
		Placer.AddHits(Tests::MakeHits({ 53.0 }), Spacing, false, Orientation, DabsAfterReset);
		TestTrue(TEXT("The first hit after a reset places a dab"), Tests::XsOf(DabsAfterReset) == TArray<double>({ 53.0 }));
	}

	{
		// The drag leaves the mesh after 5 and comes back at 100.
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0, 5.0, -1.0, 100.0, 104.0, 111.0 }), Spacing, false, Orientation, Dabs);
		TestTrue(TEXT("A miss starts a new run"), Tests::XsOf(Dabs) == TArray<double>({ 0.0, 100.0, 111.0 }));

		// A miss at the end of one tick still breaks the run for the next tick.
		TArray<FMeshPaintDab> NewDabs;
		Placer.AddHits(Tests::MakeHits({ 112.0, -1.0 }), Spacing, false, Orientation, NewDabs);
		Placer.AddHits(Tests::MakeHits({ 113.0 }), Spacing, false, Orientation, NewDabs);
		TestTrue(TEXT("A miss is remembered across calls"), Tests::XsOf(NewDabs) == TArray<double>({ 113.0 }));
	}

	{
		const FVector Normal = FVector(1.0, 0.0, 1.0).GetSafeNormal();
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Dabs.AddDefaulted();
		Placer.AddHits(Tests::MakeHits({ 7.0 }, Normal), Spacing, true, Orientation, Dabs);
		if (TestEqual(TEXT("Dabs are appended to the array"), Dabs.Num(), 2))
		{
			TestTrue(TEXT("The erase flag is carried"), Dabs[1].bErase);
			TestEqual(TEXT("The hit normal is carried"), Dabs[1].Normal, Normal);
			TestEqual(TEXT("The hit location is carried"), Dabs[1].Location, FVector(7.0, 0.0, 0.0));
		}

		TArray<FMeshPaintDab> PaintDabs;
		Placer.Reset();
		Placer.AddHits(Tests::MakeHits({ 7.0 }, Normal), Spacing, false, Orientation, PaintDabs);
		TestTrue(TEXT("A paint dab does not erase"), PaintDabs.Num() == 1 && !PaintDabs[0].bErase);
	}

	// Orientation. The view up is not the default up, so a dab that kept the default tangent fails.
	FMeshPaintDabOrientation ViewOrientation;
	ViewOrientation.ViewUp = FVector(0.0, 1.0, 0.0);
	FMeshPaintDabOrientation PathOrientation = ViewOrientation;
	PathOrientation.bFollowPath = true;

	{
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0, 10.0, 20.0 }), Spacing, false, ViewOrientation, Dabs);
		TestEqual(TEXT("Follow Path off: every hit gets its dab at once"), Dabs.Num(), 3);
		for (FMeshPaintDab const& Dab : Dabs)
		{
			TestEqual(TEXT("Follow Path off: the dab tangent is the view up"), Dab.Tangent, ViewOrientation.ViewUp);
		}
	}

	{
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0, 10.0, 20.0 }), Spacing, false, PathOrientation, Dabs);
		if (TestEqual(TEXT("Follow Path: three hits a spacing apart give three dabs"), Dabs.Num(), 3))
		{
			TestTrue(TEXT("Follow Path: the dabs keep their order"), Tests::XsOf(Dabs) == TArray<double>({ 0.0, 10.0, 20.0 }));
			for (FMeshPaintDab const& Dab : Dabs)
			{
				TestEqual(FString::Printf(TEXT("Follow Path: the dab at %g points along the stroke"), Dab.Location.X), Dab.Tangent.GetSafeNormal(), FVector(1.0, 0.0, 0.0));
			}
		}
	}

	{
		// A click without a drag.
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0 }), Spacing, false, PathOrientation, Dabs);
		TestEqual(TEXT("Follow Path: the first dab waits for a direction"), Dabs.Num(), 0);
		Placer.Flush(PathOrientation, Dabs);
		if (TestEqual(TEXT("Follow Path: a flush emits the waiting dab"), Dabs.Num(), 1))
		{
			TestEqual(TEXT("Follow Path: a flushed dab uses the view up"), Dabs[0].Tangent, PathOrientation.ViewUp);
		}
		TArray<FMeshPaintDab> DabsAfterFlush;
		Placer.Flush(PathOrientation, DabsAfterFlush);
		TestEqual(TEXT("Follow Path: a second flush emits nothing"), DabsAfterFlush.Num(), 0);
	}

	{
		// The stroke leaves the mesh and comes back. No direction bridges the gap.
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0, -1.0, 100.0 }), Spacing, false, PathOrientation, Dabs);
		if (TestEqual(TEXT("Follow Path: a miss emits the waiting dab"), Dabs.Num(), 1))
		{
			TestEqual(TEXT("Follow Path: the dab before the miss uses the view up"), Dabs[0].Tangent, PathOrientation.ViewUp);
		}

		TArray<FMeshPaintDab> FlushedDabs = Dabs;
		Placer.Flush(PathOrientation, FlushedDabs);
		if (TestEqual(TEXT("Follow Path: the first dab after the miss waits until the flush"), FlushedDabs.Num(), 2))
		{
			TestEqual(TEXT("Follow Path: the dab after the miss is the new hit"), FlushedDabs[1].Location, FVector(100.0, 0.0, 0.0));
			TestEqual(TEXT("Follow Path: the flushed dab after the miss uses the view up"), FlushedDabs[1].Tangent, PathOrientation.ViewUp);
		}

		FMeshPaintDabPlacer NextHitPlacer;
		TArray<FMeshPaintDab> NextHitDabs;
		NextHitPlacer.AddHits(Tests::MakeHits({ 0.0, -1.0, 100.0 }), Spacing, false, PathOrientation, NextHitDabs);
		NextHitPlacer.AddHits(Tests::MakeHits({ 90.0 }), Spacing, false, PathOrientation, NextHitDabs);
		if (TestEqual(TEXT("Follow Path: a hit after the miss emits the waiting dab"), NextHitDabs.Num(), 3))
		{
			TestEqual(TEXT("Follow Path: the dab after the miss points to the next dab"), NextHitDabs[1].Tangent.GetSafeNormal(), FVector(-1.0, 0.0, 0.0));
			TestEqual(TEXT("Follow Path: the next dab after the miss points the same way"), NextHitDabs[2].Tangent.GetSafeNormal(), FVector(-1.0, 0.0, 0.0));
		}
	}

	{
		FMeshPaintDabPlacer Placer;
		TArray<FMeshPaintDab> Dabs;
		Placer.AddHits(Tests::MakeHits({ 0.0 }), Spacing, false, PathOrientation, Dabs);
		Placer.Reset();
		Placer.Flush(PathOrientation, Dabs);
		TestEqual(TEXT("Follow Path: a reset drops the waiting dab"), Dabs.Num(), 0);
	}

	return true;
}

namespace UE::MeshPaintingToolset::Tests
{
	/** A downward ray at X, from 100 above the plane Z = 0. */
	static FRay MakeDownRay(const double InX)
	{
		return FRay(FVector(InX, 0.0, 100.0), FVector(0.0, 0.0, -1.0));
	}

	/** Traces rays against the plane Z = 0, which has a hole for X of InHoleMin and up. */
	static TArray<FMeshPaintTraceHit> TracePlane(TConstArrayView<FRay> InRays, const double InHoleMin = TNumericLimits<double>::Max())
	{
		TArray<FMeshPaintTraceHit> Hits;
		for (FRay const& Ray : InRays)
		{
			FMeshPaintTraceHit& Hit = Hits.AddDefaulted_GetRef();
			Hit.bHit = Ray.Origin.X < InHoleMin;
			Hit.Location = FVector(Ray.Origin.X, 0.0, 0.0);
			Hit.Normal = FVector::UpVector;
			Hit.Distance = 100.0f;
		}
		return Hits;
	}

	static double GetLargestGap(TConstArrayView<FMeshPaintTraceHit> InHits)
	{
		double Largest = 0.0;
		for (int32 Index = 1; Index < InHits.Num(); ++Index)
		{
			Largest = FMath::Max(Largest, FVector::Distance(InHits[Index - 1].Location, InHits[Index].Location));
		}
		return Largest;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintStrokeTracerTest, "Editor.MeshPainting.Toolset.StrokeTracer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintStrokeTracerTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;

	const double Spacing = 10.0;
	const double Radius = 40.0;
	const auto TracePlane = [](TConstArrayView<FRay> InRays)
	{
		return Tests::TracePlane(InRays);
	};

	{
		FMeshPaintStrokeTracer Tracer;
		TArray<FMeshPaintTraceHit> Hits;
		const FMeshPaintTraceHit First = Tracer.AddRay(Tests::MakeDownRay(0.0), Spacing, Radius, TracePlane, Hits);
		TestTrue(TEXT("The first ray hits"), First.bHit);
		TestEqual(TEXT("The first ray is traced alone"), Hits.Num(), 1);

		const FMeshPaintTraceHit Second = Tracer.AddRay(Tests::MakeDownRay(100.0), Spacing, Radius, TracePlane, Hits);
		TestEqual(TEXT("The returned hit is the one of the new ray"), Second.Location, FVector(100.0, 0.0, 0.0));
		TestEqual(TEXT("A move of ten spacings is filled with rays half a spacing apart"), Hits.Num(), 21);
		TestTrue(TEXT("No two hits are more than half a spacing apart"), Tests::GetLargestGap(Hits) <= Spacing * 0.5 + UE_DOUBLE_KINDA_SMALL_NUMBER);
		if (!Hits.IsEmpty())
		{
			TestEqual(TEXT("The hits end at the new ray"), Hits.Last().Location, FVector(100.0, 0.0, 0.0));
		}

		Tracer.Reset();
		TArray<FMeshPaintTraceHit> AfterReset;
		Tracer.AddRay(Tests::MakeDownRay(500.0), Spacing, Radius, TracePlane, AfterReset);
		TestEqual(TEXT("After a reset the next ray is traced alone"), AfterReset.Num(), 1);
	}

	{
		// The new ray falls in the hole: the move is measured at the depth of the last hit, so the rays before the hole still hit.
		const auto TraceWithHole = [](TConstArrayView<FRay> InRays)
		{
			return Tests::TracePlane(InRays, 50.0);
		};
		FMeshPaintStrokeTracer Tracer;
		TArray<FMeshPaintTraceHit> Hits;
		Tracer.AddRay(Tests::MakeDownRay(0.0), Spacing, Radius, TraceWithHole, Hits);
		const FMeshPaintTraceHit Missed = Tracer.AddRay(Tests::MakeDownRay(100.0), Spacing, Radius, TraceWithHole, Hits);
		TestFalse(TEXT("The new ray misses"), Missed.bHit);
		int32 NumHitsBeforeHole = 0;
		for (FMeshPaintTraceHit const& Hit : Hits)
		{
			NumHitsBeforeHole += Hit.bHit ? 1 : 0;
		}
		TestEqual(TEXT("Rays half a spacing apart reach the hole"), NumHitsBeforeHole, 10);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintAirbrushTest, "Editor.MeshPainting.Toolset.Airbrush", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintAirbrushTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;

	FMeshPaintDab CursorDab;
	CursorDab.Location = FVector(7.0, 0.0, 0.0);
	CursorDab.Normal = FVector::UpVector;
	CursorDab.Tangent = FVector::ForwardVector;
	CursorDab.bErase = true;
	const TOptional<FMeshPaintDab> OnSurface(CursorDab);
	const TOptional<FMeshPaintDab> OffSurface;
	// The cases below use a fixed rate, 20 dabs a second, one every 0.05 s.
	const double Rate = 20.0;

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		for (int32 Tick = 0; Tick < 60; ++Tick)
		{
			Airbrush.AddTime(1.0 / 60.0, Rate, OnSurface, Dabs);
		}
		TestEqual(TEXT("RateIndependentOfTicks: one second in 60 ticks"), Dabs.Num(), 20);

		FMeshPaintAirbrush CoarseAirbrush;
		TArray<FMeshPaintDab> CoarseDabs;
		for (int32 Tick = 0; Tick < 4; ++Tick)
		{
			CoarseAirbrush.AddTime(0.25, Rate, OnSurface, CoarseDabs);
		}
		TestEqual(TEXT("RateIndependentOfTicks: one second in 4 ticks"), CoarseDabs.Num(), 20);
	}

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		Airbrush.NotifyDabPlaced();
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		TestEqual(TEXT("MovementDabResetsWait"), Dabs.Num(), 0);
	}

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(1.0, Rate, OffSurface, Dabs);
		TestEqual(TEXT("OffSurfaceRestartsWait: nothing off the surface"), Dabs.Num(), 0);
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		TestEqual(TEXT("OffSurfaceRestartsWait: no stored-up dabs on return"), Dabs.Num(), 0);
		Airbrush.AddTime(0.01, Rate, OnSurface, Dabs);
		TestEqual(TEXT("OffSurfaceRestartsWait: a full interval on the surface gives a dab"), Dabs.Num(), 1);
	}

	{
		// Leaving the surface part way through a wait drops the time already waited.
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		Airbrush.AddTime(0.001, Rate, OffSurface, Dabs);
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		TestEqual(TEXT("OffSurfaceRestartsWait: a wait cut by leaving the surface starts over"), Dabs.Num(), 0);
	}

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(0.04, Rate, OnSurface, Dabs);
		Airbrush.Reset();
		Airbrush.AddTime(0.02, Rate, OnSurface, Dabs);
		TestEqual(TEXT("ResetRestartsWait"), Dabs.Num(), 0);
	}

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(2.0, Rate, OnSurface, Dabs);
		TestEqual(TEXT("HitchIsCapped: a 2 second tick counts as a quarter of a second"), Dabs.Num(), 5);
	}

	{
		// Held still, the brush lays dabs as if it moved one radius per second.
		TestEqual(TEXT("HeldStillMatchesSlowMove: spacing 0.25 gives 4 dabs a second"), FMeshPaintAirbrush::GetDabsPerSecond(0.25f), 4.0, 1.e-9);
		TestEqual(TEXT("HeldStillMatchesSlowMove: spacing 0.5 gives 2 dabs a second"), FMeshPaintAirbrush::GetDabsPerSecond(0.5f), 2.0, 1.e-9);
		TestEqual(TEXT("HeldStillMatchesSlowMove: a zero spacing is clamped like the spacing setting"), FMeshPaintAirbrush::GetDabsPerSecond(0.0f), 20.0, 1.e-9);
	}

	{
		FMeshPaintAirbrush Airbrush;
		TArray<FMeshPaintDab> Dabs;
		Airbrush.AddTime(0.05, Rate, OnSurface, Dabs);
		if (TestEqual(TEXT("DabIsTheCursorDab: one dab"), Dabs.Num(), 1))
		{
			TestEqual(TEXT("DabIsTheCursorDab: location"), Dabs[0].Location, CursorDab.Location);
			TestEqual(TEXT("DabIsTheCursorDab: normal"), Dabs[0].Normal, CursorDab.Normal);
			TestEqual(TEXT("DabIsTheCursorDab: tangent"), Dabs[0].Tangent, CursorDab.Tangent);
			TestTrue(TEXT("DabIsTheCursorDab: erase"), Dabs[0].bErase);
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
