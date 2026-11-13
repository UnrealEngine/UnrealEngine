// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "HolePunch/UnrealCanvasHolePunchBinding.h"
#include "HolePunch/SUnrealCanvasPunchCutout.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::UnrealCanvasBridge::Tests::PunchCovers
{
	/** The area the parts fill, which overlapping parts would count twice. */
	float AreaOf(const TArray<FBox2f>& Parts)
	{
		float Area = 0.0f;
		for (const FBox2f& Part : Parts)
		{
			Area += Part.GetArea();
		}
		return Area;
	}

	/** Whether two boxes match to within a rounding error. */
	bool SameBox(const FBox2f& Actual, const FBox2f& Expected)
	{
		return Actual.Min.Equals(Expected.Min, 1.e-4f) && Actual.Max.Equals(Expected.Max, 1.e-4f);
	}

	/** Whether any part reaches into the box by more than a rounding error. */
	bool AnyPartInside(const TArray<FBox2f>& Parts, const FBox2f& Box)
	{
		for (const FBox2f& Part : Parts)
		{
			const float Width = FMath::Min(Part.Max.X, Box.Max.X) - FMath::Max(Part.Min.X, Box.Min.X);
			const float Height = FMath::Min(Part.Max.Y, Box.Max.Y) - FMath::Max(Part.Min.Y, Box.Min.Y);
			if (Width > KINDA_SMALL_NUMBER && Height > KINDA_SMALL_NUMBER)
			{
				return true;
			}
		}
		return false;
	}

	const TCHAR* CoveredRect = TEXT("{\"seq\":1,\"x\":50,\"y\":60,\"w\":100,\"h\":200,\"dpr\":1,\"vis\":true,"
		"\"view\":\"live\",\"file\":\"UnrealCanvasViewport.1\",\"hash\":\"\","
		"\"covers\":[{\"x\":10,\"y\":20,\"w\":30,\"h\":40},{\"x\":0,\"y\":0,\"w\":0,\"h\":10},\"menu\",{\"x\":90,\"y\":180,\"w\":20,\"h\":40}],"
		"\"extra\":[{\"x\":200,\"y\":60,\"w\":50,\"h\":50,\"vis\":true,\"view\":\"video\",\"file\":\"C:/clips/a.mp4\",\"hash\":\"a\","
		"\"covers\":[{\"x\":25,\"y\":0,\"w\":25,\"h\":50}]}]}");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchCovers,
	"UnrealCanvas.HolePunch.Covers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchCovers::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::PunchCovers;

	const FBox2f Bounds(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f));

	const TArray<FBox2f> Whole = SUnrealCanvasPunchCutout::Uncovered(Bounds, {});
	TestEqual(TEXT("No cover leaves one part"), Whole.Num(), 1);
	TestEqual(TEXT("No cover leaves the whole surface"), AreaOf(Whole), 10000.0f);

	const FBox2f Middle(FVector2f(40.0f, 40.0f), FVector2f(60.0f, 60.0f));
	const TArray<FBox2f> AroundMiddle = SUnrealCanvasPunchCutout::Uncovered(Bounds, { Middle });
	TestEqual(TEXT("A cover in the middle leaves four parts"), AroundMiddle.Num(), 4);
	TestEqual(TEXT("The parts fill all but the cover, once"), AreaOf(AroundMiddle), 10000.0f - 400.0f);
	TestFalse(TEXT("No part reaches into the cover"), AnyPartInside(AroundMiddle, Middle));

	const FBox2f OverEdge(FVector2f(90.0f, -10.0f), FVector2f(120.0f, 20.0f));
	const TArray<FBox2f> BesideEdge = SUnrealCanvasPunchCutout::Uncovered(Bounds, { OverEdge });
	TestEqual(TEXT("A cover over a corner leaves two parts"), BesideEdge.Num(), 2);
	TestEqual(TEXT("Only the cover's part on the surface is left out"), AreaOf(BesideEdge), 10000.0f - 200.0f);

	const FBox2f Overlapping(FVector2f(50.0f, 50.0f), FVector2f(70.0f, 70.0f));
	const TArray<FBox2f> AroundBoth = SUnrealCanvasPunchCutout::Uncovered(Bounds, { Middle, Overlapping });
	TestEqual(TEXT("Overlapping covers leave out their union once"), AreaOf(AroundBoth), 10000.0f - 700.0f);
	TestFalse(TEXT("No part reaches into the first cover"), AnyPartInside(AroundBoth, Middle));
	TestFalse(TEXT("No part reaches into the second cover"), AnyPartInside(AroundBoth, Overlapping));

	const FBox2f Everything(FVector2f(-1.0f, -1.0f), FVector2f(101.0f, 101.0f));
	TestTrue(TEXT("A cover over all of it leaves nothing"), SUnrealCanvasPunchCutout::Uncovered(Bounds, { Everything }).IsEmpty());

	const FBox2f Sliver(FVector2f(0.2f, 0.0f), FVector2f(100.0f, 100.0f));
	TestTrue(TEXT("A sliver thinner than half a unit is dropped"), SUnrealCanvasPunchCutout::Uncovered(Bounds, { Sliver }).IsEmpty());

	const FVector2f SurfaceSize(200.0f, 100.0f);
	const FBox2f MenuFraction(FVector2f(0.5f, 0.0f), FVector2f(0.75f, 0.5f));
	TestTrue(TEXT("The cursor in a cover is over it"), SUnrealCanvasPunchCutout::IsOverCover(FVector2f(120.0f, 20.0f), SurfaceSize, { MenuFraction }));
	TestFalse(TEXT("The cursor beside a cover is not"), SUnrealCanvasPunchCutout::IsOverCover(FVector2f(90.0f, 20.0f), SurfaceSize, { MenuFraction }));
	TestFalse(TEXT("The cursor is over no cover when there is none"), SUnrealCanvasPunchCutout::IsOverCover(FVector2f(120.0f, 20.0f), SurfaceSize, {}));

	TArray<FBox2f> Parts = SUnrealCanvasPunchCutout::Uncovered(Bounds, { Middle });
	const FVector2f BelowMiddle(50.0f, 80.0f);
	SUnrealCanvasPunchCutout::MovePartAtPointLast(Parts, BelowMiddle);
	TestTrue(TEXT("The part under the cursor paints last"), Parts.Last().IsInsideOrOn(BelowMiddle));
	TestEqual(TEXT("Moving a part keeps every part"), AreaOf(Parts), 10000.0f - 400.0f);

	TStrongObjectPtr<UUnrealCanvasHolePunchBinding> Binding(NewObject<UUnrealCanvasHolePunchBinding>());
	TestTrue(TEXT("The punch says it cuts covers"), Binding->GetPunchFeatures().Contains(TEXT("\"covers\"")));
	TestTrue(TEXT("The punch says it cuts covers out of 3D views"), Binding->GetPunchFeatures().Contains(TEXT("\"sceneCovers\"")));

	Binding->SetRect(CoveredRect);
	const FUnrealCanvasHolePunchRect Latest = Binding->GetLatest();
	if (TestEqual(TEXT("Covers without area or not boxes are skipped"), Latest.Covers.Num(), 2))
	{
		TestTrue(TEXT("A cover is a fraction of the surface's size"),
			SameBox(Latest.Covers[0], FBox2f(FVector2f(0.1f, 0.1f), FVector2f(0.4f, 0.3f))));
		TestTrue(TEXT("A cover past the surface's edge is kept, the cutout clips it"),
			SameBox(Latest.Covers[1], FBox2f(FVector2f(0.9f, 0.9f), FVector2f(1.1f, 1.1f))));
	}
	const TArray<FUnrealCanvasHolePunchRect> Surfaces = Binding->GetSurfaces();
	if (TestEqual(TEXT("The extra surface is parsed"), Surfaces.Num(), 1)
		&& TestEqual(TEXT("An extra surface takes covers too"), Surfaces[0].Covers.Num(), 1))
	{
		TestTrue(TEXT("An extra surface's cover is a fraction of its own size"),
			SameBox(Surfaces[0].Covers[0], FBox2f(FVector2f(0.5f, 0.0f), FVector2f(1.0f, 1.0f))));
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
