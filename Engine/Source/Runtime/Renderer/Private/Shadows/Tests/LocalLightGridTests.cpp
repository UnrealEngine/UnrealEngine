// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Shadows/LocalLightGrid.h"

namespace UE::Shadow::LocalLightGridTests
{

static FBox MakeSphereBox(const FSphere& Sphere)
{
	return FBox(Sphere.Center - FVector(Sphere.W), Sphere.Center + FVector(Sphere.W));
}

struct FRandomScene
{
	explicit FRandomScene(int32 Seed)
		: Random(Seed)
	{
	}

	FVector RandomPoint()
	{
		return FVector(Random.FRandRange(-WorldExtent, WorldExtent), Random.FRandRange(-WorldExtent, WorldExtent), Random.FRandRange(-WorldExtent * 0.1, WorldExtent * 0.1));
	}

	// Mostly lights inside a few cells, some covering many cells, a few covering more cells than a light is binned in.
	FSphere RandomLight()
	{
		const float SizePick = Random.FRand();
		double Radius = Random.FRandRange(50.0, 2000.0);
		if (SizePick > 0.97f)
		{
			Radius = Random.FRandRange(20000.0, 60000.0);
		}
		else if (SizePick > 0.85f)
		{
			Radius = Random.FRandRange(2000.0, 12000.0);
		}

		return FSphere(RandomPoint(), Radius);
	}

	// A query box contains the light's sphere box, sometimes with a margin.
	FBox RandomQueryBox(const FSphere& Light)
	{
		const FBox SphereBox = MakeSphereBox(Light);
		return Random.FRand() < 0.5f ? SphereBox : SphereBox.ExpandBy(Light.W * Random.FRandRange(0.0, 0.5));
	}

	FBoxCenterAndExtent RandomQuery()
	{
		const double Extent = Random.FRand() < 0.95f ? Random.FRandRange(10.0, 3000.0) : Random.FRandRange(20000.0, 200000.0);
		return FBoxCenterAndExtent(RandomPoint(), FVector(Extent, Extent * Random.FRandRange(0.2, 1.0), Extent * Random.FRandRange(0.2, 1.0)));
	}

	FRandomStream Random;
	double WorldExtent = 100000.0;
};

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalLightGridRandomOpsTest, "System.Renderer.Shadow.LocalLightGrid.RandomOpsMatchBruteForce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLocalLightGridRandomOpsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow;
	using namespace UE::Shadow::LocalLightGridTests;

	constexpr int32 NumLights = 400;
	constexpr int32 NumRounds = 60;
	constexpr int32 NumQueriesPerRound = 200;
	constexpr double Slack = 1.0;

	FRandomScene Scene(1234);
	FLocalLightGrid Grid;
	TMap<int32, FBoxCenterAndExtent> QueryBoxes;
	int64 NumVisits = 0;
	for (int32 Round = 0; Round < NumRounds; ++Round)
	{
		// Add, move, resize and remove lights; occasionally shift the world.
		for (int32 Op = 0; Op < NumLights / 2; ++Op)
		{
			const int32 LightIndex = Scene.Random.RandHelper(NumLights);
			if (QueryBoxes.Contains(LightIndex) && Scene.Random.FRand() < 0.2f)
			{
				Grid.Remove(LightIndex);
				QueryBoxes.Remove(LightIndex);
				continue;
			}

			const FSphere Light = Scene.RandomLight();
			const FBox QueryBox = Scene.RandomQueryBox(Light);
			Grid.Set(LightIndex, Light, QueryBox);
			QueryBoxes.Add(LightIndex, FBoxCenterAndExtent(QueryBox));
		}

		if (Round % 10 == 9)
		{
			const FVector Offset = Scene.RandomPoint();
			Grid.ApplyWorldOffset(Offset);
			for (TPair<int32, FBoxCenterAndExtent>& QueryBox : QueryBoxes)
			{
				QueryBox.Value.Center += FVector4(Offset, 0.0);
			}
		}

		const FString IntegrityError = Grid.CheckIntegrity();
		if (!IntegrityError.IsEmpty())
		{
			AddError(FString::Printf(TEXT("Round %d: integrity: %s"), Round, *IntegrityError));
			return false;
		}

		TestEqual(TEXT("Grid holds every set light"), Grid.Num(), QueryBoxes.Num());

		// Every light whose query box intersects the query is visited once; an extra light is within the slack.
		for (int32 Query = 0; Query < NumQueriesPerRound; ++Query)
		{
			const FBoxCenterAndExtent Box = Scene.RandomQuery();
			const FBoxCenterAndExtent Padded(FVector(Box.Center), FVector(Box.Extent) + FVector(Slack));
			TMap<int32, int32> Visits;
			Grid.ForEachOverlapping(Box, [&Visits](const FLocalLightGrid::FLight& Light)
			{
				++Visits.FindOrAdd(Light.LightIndex);
			});

			for (const TPair<int32, int32>& Visit : Visits)
			{
				const FBoxCenterAndExtent* QueryBox = QueryBoxes.Find(Visit.Key);
				if (Visit.Value != 1 || !QueryBox || !Intersect(*QueryBox, Padded))
				{
					AddError(FString::Printf(TEXT("Round %d query %d: light %d visited %d times, expected once and only if it overlaps"), Round, Query, Visit.Key, Visit.Value));
					return false;
				}
			}

			for (const TPair<int32, FBoxCenterAndExtent>& QueryBox : QueryBoxes)
			{
				if (Intersect(QueryBox.Value, Box) && !Visits.Contains(QueryBox.Key))
				{
					AddError(FString::Printf(TEXT("Round %d query %d: overlapping light %d not visited"), Round, Query, QueryBox.Key));
					return false;
				}
			}

			NumVisits += Visits.Num();
		}
	}

	for (const TPair<int32, FBoxCenterAndExtent>& QueryBox : QueryBoxes)
	{
		Grid.Remove(QueryBox.Key);
	}

	TestEqual(TEXT("Grid is empty after removing every light"), Grid.Num(), 0);
	TestTrue(TEXT("Grid is consistent after removing every light"), Grid.CheckIntegrity().IsEmpty());
	TestTrue(TEXT("Queries returned non-trivial results"), NumVisits > 10000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalLightGridTouchingBoxTest, "System.Renderer.Shadow.LocalLightGrid.TouchingBoxFarFromOrigin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLocalLightGridTouchingBoxTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow;
	using namespace UE::Shadow::LocalLightGridTests;

	// A box whose min X equals the sphere's max X: the sphere box rebuilt through center and extent ends an ulp before it.
	struct FCase
	{
		double LightX;
		double Radius;
		double BoxExtent;
		double BoxX;
	};

	const FCase Cases[] =
	{
		{ -8817.274325283477, 1929.4521296641442, 448.1216125488281, -6439.700583070505 },
		{ -32531.774782020366, 2273.5388225432725, 270.22210693359375, -29988.0138525435 },
		{ -2122.395792582771, 2558.904060650592, 297.7006530761719, 734.2089211439929 },
	};

	for (const FCase& Case : Cases)
	{
		const FSphere Light(FVector(Case.LightX, 0.0, 0.0), Case.Radius);
		FLocalLightGrid Grid;
		Grid.Set(0, Light, MakeSphereBox(Light));

		const FBoxCenterAndExtent Box(FVector(Case.BoxX, 0.0, 0.0), FVector(Case.BoxExtent));
		const FLocalLightGrid::FLight* Stored = Grid.Find(0);
		TestTrue(TEXT("The stored query box ends before the touching box"), Stored && !Intersect(Stored->QueryBounds, Box));

		int32 NumVisits = 0;
		Grid.ForEachOverlapping(Box, [&NumVisits](const FLocalLightGrid::FLight&)
		{
			++NumVisits;
		});

		TestEqual(FString::Printf(TEXT("Light at X %.17g touching a box at X %.17g is visited"), Case.LightX, Case.BoxX), NumVisits, 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalLightGridMoveWithinCellTest, "System.Renderer.Shadow.LocalLightGrid.MoveWithinCell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLocalLightGridMoveWithinCellTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow;
	using namespace UE::Shadow::LocalLightGridTests;

	// Both query boxes lie inside one cell, so the move keeps the light's cells and only its box changes.
	const FSphere Before(FVector(1000.0), 100.0);
	const FSphere After(FVector(3000.0, 1000.0, 1000.0), 100.0);
	FLocalLightGrid Grid;
	Grid.Set(0, Before, MakeSphereBox(Before));
	Grid.Set(0, After, MakeSphereBox(After));
	TestTrue(TEXT("Grid is consistent after a move within one cell"), Grid.CheckIntegrity().IsEmpty());

	int32 NumVisits = 0;
	Grid.ForEachOverlapping(FBoxCenterAndExtent(After.Center, FVector(10.0)), [&NumVisits](const FLocalLightGrid::FLight&)
	{
		++NumVisits;
	});

	TestEqual(TEXT("The moved light is visited at its new position"), NumVisits, 1);
	return true;
}

#endif
