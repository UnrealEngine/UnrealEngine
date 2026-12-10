// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/EngineTypes.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Physics/BodyAngularVelocityLimit.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/ConvexElem.h"
#include "PhysicsEngine/SphereElem.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyAngularVelocityLimitTest, "System.Engine.Physics.BodyAngularVelocityLimit", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace
{
	FKAggregateGeom MakeBoxGeom(float X, float Y, float Z)
	{
		FKAggregateGeom Geom;
		Geom.BoxElems.Add(FKBoxElem(X, Y, Z));
		return Geom;
	}

	// The eight corners of an axis-aligned slab, as a convex element
	FKConvexElem MakeConvexSlab(float X, float Y, float Z)
	{
		FKConvexElem Slab;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Slab.VertexData.Add(FVector((Corner & 1) ? X : -X, (Corner & 2) ? Y : -Y, (Corner & 4) ? Z : -Z) * 0.5);
		}
		Slab.ElemBox = FBox(FVector(-X, -Y, -Z) * 0.5, FVector(X, Y, Z) * 0.5);
		return Slab;
	}
}

bool FBodyAngularVelocityLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::Physics;

	const float Dt = 1.0f / 30.0f;
	const float Fraction = 0.4f;
	const FKAggregateGeom Cube = MakeBoxGeom(100.0f, 100.0f, 100.0f);

	// Invalid or degenerate input gives no estimate
	TestEqual(TEXT("Empty geometry gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(FKAggregateGeom(), FVector::OneVector, Dt, Fraction), 0.0f);
	TestEqual(TEXT("Zero dt gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(Cube, FVector::OneVector, 0.0f, Fraction), 0.0f);
	TestEqual(TEXT("Zero fraction gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(Cube, FVector::OneVector, Dt, 0.0f), 0.0f);
	TestEqual(TEXT("Negative fraction gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(Cube, FVector::OneVector, Dt, -1.0f), 0.0f);

	// 100 cm cube: 0.4 * 100 / (86.6 * dt) = 13.86 rad/s
	const float CubeRadians = EstimateSafeMaxAngularVelocityInRadians(Cube, FVector::OneVector, Dt, Fraction);
	TestNearlyEqual(TEXT("Cube estimate"), CubeRadians, 13.856f, 0.02f);

	// 96 x 96 x 390 cm statue: 0.4 * 96 / (206.5 * dt) = 5.58 rad/s
	const FKAggregateGeom Statue = MakeBoxGeom(96.0f, 96.0f, 390.0f);
	const float StatueRadians = EstimateSafeMaxAngularVelocityInRadians(Statue, FVector::OneVector, Dt, Fraction);
	TestNearlyEqual(TEXT("Statue estimate"), StatueRadians, 5.579f, 0.02f);

	// Halving the step doubles the estimate; halving the fraction halves it
	TestNearlyEqual(TEXT("Estimate scales with 1/dt"), EstimateSafeMaxAngularVelocityInRadians(Statue, FVector::OneVector, Dt * 0.5f, Fraction), StatueRadians * 2.0f, 0.001f);
	TestNearlyEqual(TEXT("Estimate scales with the fraction"), EstimateSafeMaxAngularVelocityInRadians(Statue, FVector::OneVector, Dt, Fraction * 0.5f), StatueRadians * 0.5f, 0.001f);

	// 20 x 20 x 400 cm pole: 0.4 * 20 / (200.5 * dt) = 1.20 rad/s. The estimate applies no floor; callers decide one
	TestNearlyEqual(TEXT("Pole estimate"), EstimateSafeMaxAngularVelocityInRadians(MakeBoxGeom(20.0f, 20.0f, 400.0f), FVector::OneVector, Dt, Fraction), 1.197f, 0.005f);

	// Per shape: a 200 x 200 x 20 slab under a 60 cm cube counts the slab's 20 cm, not the 80 cm height of the union.
	// Union half-diagonal sqrt(100^2 + 100^2 + 40^2) = 147.0: 0.4 * 20 / (147.0 * dt) at 60 Hz = 3.27 rad/s
	FKAggregateGeom Aggregate = MakeBoxGeom(200.0f, 200.0f, 20.0f);
	FKBoxElem CubeOnSlab(60.0f, 60.0f, 60.0f);
	CubeOnSlab.Center = FVector(0.0, 0.0, 40.0);
	Aggregate.BoxElems.Add(CubeOnSlab);
	const float AggregateRadians = EstimateSafeMaxAngularVelocityInRadians(Aggregate, FVector::OneVector, 1.0f / 60.0f, Fraction);
	TestNearlyEqual(TEXT("Aggregate estimate uses the thinnest shape"), AggregateRadians, 3.266f, 0.02f);
	const float UnionBoxRadians = EstimateSafeMaxAngularVelocityInRadians(MakeBoxGeom(200.0f, 200.0f, 80.0f), FVector::OneVector, 1.0f / 60.0f, Fraction);
	TestTrue(TEXT("One box the size of the union would allow a far higher estimate"), UnionBoxRadians > AggregateRadians * 3.0f);

	// Non-uniform scale measures the shape Chaos builds: a 100 cm cube element scaled (0.1, 0.1, 4) is a 10 x 10 x 400 plank
	const float PlankRadians = EstimateSafeMaxAngularVelocityInRadians(MakeBoxGeom(10.0f, 10.0f, 400.0f), FVector::OneVector, Dt, Fraction);
	TestNearlyEqual(TEXT("Plank estimate"), PlankRadians, 0.5996f, 0.005f);
	TestNearlyEqual(TEXT("Stretched cube measures as the plank"), EstimateSafeMaxAngularVelocityInRadians(Cube, FVector(0.1, 0.1, 4.0), Dt, Fraction), PlankRadians, 0.001f);
	TestNearlyEqual(TEXT("Mirrored scale measures the same shape"), EstimateSafeMaxAngularVelocityInRadians(Cube, FVector(-0.1, 0.1, 4.0), Dt, Fraction), PlankRadians, 0.001f);

	// A rotated thin plate keeps its thickness: its bounds in body space would read about 71 cm thick, 71x too high.
	// Only the angular radius grows a little with the rotated bounds
	const FKAggregateGeom Plate = MakeBoxGeom(100.0f, 100.0f, 1.0f);
	const float PlateRadians = EstimateSafeMaxAngularVelocityInRadians(Plate, FVector::OneVector, Dt, Fraction);
	TestNearlyEqual(TEXT("Plate estimate"), PlateRadians, 0.1697f, 0.002f);
	FKAggregateGeom RotatedPlate = Plate;
	RotatedPlate.BoxElems[0].Rotation = FRotator(0.0, 0.0, 45.0);
	TestNearlyEqual(TEXT("Rotated plate keeps its thickness"), EstimateSafeMaxAngularVelocityInRadians(RotatedPlate, FVector::OneVector, Dt, Fraction), PlateRadians, 0.003f);

	// A convex slab is measured by its own bounds, with and without rotation
	FKAggregateGeom ConvexSlab;
	ConvexSlab.ConvexElems.Add(MakeConvexSlab(100.0f, 100.0f, 2.0f));
	const float ConvexSlabRadians = EstimateSafeMaxAngularVelocityInRadians(ConvexSlab, FVector::OneVector, Dt, Fraction);
	TestNearlyEqual(TEXT("Convex slab matches the box of the same size"), ConvexSlabRadians, EstimateSafeMaxAngularVelocityInRadians(MakeBoxGeom(100.0f, 100.0f, 2.0f), FVector::OneVector, Dt, Fraction), 0.001f);
	FKAggregateGeom RotatedConvexSlab = ConvexSlab;
	RotatedConvexSlab.ConvexElems[0].SetTransform(FTransform(FRotator(0.0, 0.0, 45.0)));
	TestNearlyEqual(TEXT("Rotated convex slab keeps its thickness"), EstimateSafeMaxAngularVelocityInRadians(RotatedConvexSlab, FVector::OneVector, Dt, Fraction), ConvexSlabRadians, 0.005f);

	// Non-uniform scale after a rotation shears a convex shape: a 100 x 10 x 10 bar turned 45 degrees about Z and
	// scaled (1, 10, 1) reaches about 389 cm along Y, while a composed transform would keep it within 71 cm. The
	// thickness stays 10 cm along Z, so the estimate is 0.4 * 10 / (R * dt) with R between 389 and 400
	FKAggregateGeom ShearedBar;
	ShearedBar.ConvexElems.Add(MakeConvexSlab(100.0f, 10.0f, 10.0f));
	ShearedBar.ConvexElems[0].SetTransform(FTransform(FRotator(0.0, 45.0, 0.0)));
	const float ShearedBarRadians = EstimateSafeMaxAngularVelocityInRadians(ShearedBar, FVector(1.0, 10.0, 1.0), Dt, Fraction);
	TestTrue(TEXT("Sheared convex bar uses its full extent for the angular radius"), ShearedBarRadians > 0.29f && ShearedBarRadians < 0.309f);

	// Shapes without physics collision do not count: a thin query-only trigger around the cube leaves the cube's estimate
	FKAggregateGeom CubeWithTrigger = Cube;
	FKBoxElem Trigger(300.0f, 300.0f, 2.0f);
	Trigger.SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	CubeWithTrigger.BoxElems.Add(Trigger);
	TestNearlyEqual(TEXT("Query-only shapes are skipped"), EstimateSafeMaxAngularVelocityInRadians(CubeWithTrigger, FVector::OneVector, Dt, Fraction), CubeRadians, 0.001f);
	FKAggregateGeom TriggerOnly;
	TriggerOnly.BoxElems.Add(Trigger);
	TestEqual(TEXT("A body with only query shapes gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(TriggerOnly, FVector::OneVector, Dt, Fraction), 0.0f);

	// Chaos builds a zero-sized box dimension with a tiny thickness, so the body gets a tiny estimate instead of none
	const float FlatBoxRadians = EstimateSafeMaxAngularVelocityInRadians(MakeBoxGeom(100.0f, 100.0f, 0.0f), FVector::OneVector, Dt, Fraction);
	TestTrue(TEXT("Zero-sized dimension gives a tiny estimate"), FlatBoxRadians > 0.0f && FlatBoxRadians < 1.0e-3f);

	// A lone sphere is exempt, also when a query-only shape sits beside it; a sphere with another physics shape is not
	FKAggregateGeom Sphere;
	Sphere.SphereElems.Add(FKSphereElem(50.0f));
	TestEqual(TEXT("A lone sphere gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(Sphere, FVector::OneVector, Dt, Fraction), 0.0f);
	Sphere.BoxElems.Add(Trigger);
	TestEqual(TEXT("A sphere with a query-only shape gives no estimate"), EstimateSafeMaxAngularVelocityInRadians(Sphere, FVector::OneVector, Dt, Fraction), 0.0f);
	Sphere.BoxElems.Add(FKBoxElem(20.0f, 20.0f, 20.0f));
	TestTrue(TEXT("A sphere with another physics shape gets an estimate"), EstimateSafeMaxAngularVelocityInRadians(Sphere, FVector::OneVector, Dt, Fraction) > 0.0f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
