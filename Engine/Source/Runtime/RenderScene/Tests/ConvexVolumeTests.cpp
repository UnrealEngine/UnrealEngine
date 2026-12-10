// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "ConvexVolume.h"
#include "CoreTypes.h"
#include "Math/PerspectiveMatrix.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include "TestHarness.h"

namespace UE::RenderScene::Private::ConvexVolumeTests
{
	// The cube [-1, 1]^3: a point is inside a plane when Plane.PlaneDot(Point) < 0.
	FConvexVolume MakeUnitCube()
	{
		FConvexVolume::FPlaneArray Planes;
		Planes.Add(FPlane(1, 0, 0, 1));
		Planes.Add(FPlane(-1, 0, 0, 1));
		Planes.Add(FPlane(0, 1, 0, 1));
		Planes.Add(FPlane(0, -1, 0, 1));
		Planes.Add(FPlane(0, 0, 1, 1));
		Planes.Add(FPlane(0, 0, -1, 1));
		return FConvexVolume(Planes);
	}
}

TEST_CASE("RenderScene::ConvexVolume::Intersection", "[RenderScene][Smoke]")
{
	using namespace UE::RenderScene::Private::ConvexVolumeTests;
	const FConvexVolume Cube = MakeUnitCube();

	// Six planes pad to two groups of four permuted planes.
	CHECK(Cube.PermutedPlanes.Num() == 8);

	CHECK(Cube.IntersectPoint(FVector::ZeroVector));
	CHECK_FALSE(Cube.IntersectPoint(FVector(2, 0, 0)));

	bool bFullyContained = false;
	CHECK(Cube.IntersectBox(FVector::ZeroVector, FVector(0.5), bFullyContained));
	CHECK(bFullyContained);
	CHECK(Cube.IntersectBox(FVector(1, 0, 0), FVector(0.5), bFullyContained));
	CHECK_FALSE(bFullyContained);
	CHECK_FALSE(Cube.IntersectBox(FVector(3, 0, 0), FVector(0.5)));
	CHECK(Cube.IntersectBox(FVector(3, 0, 0), FVector(-3, 0, 0), FVector(0.5)));

	const FOutcode Inside = Cube.GetBoxIntersectionOutcode(FVector::ZeroVector, FVector(0.5));
	CHECK(Inside.GetInside());
	CHECK_FALSE(Inside.GetOutside());
	const FOutcode Straddling = Cube.GetBoxIntersectionOutcode(FVector(1, 0, 0), FVector(0.5));
	CHECK(Straddling.GetInside());
	CHECK(Straddling.GetOutside());

	CHECK(Cube.IntersectSphere(FVector(1.5, 0, 0), 0.75f));
	CHECK_FALSE(Cube.IntersectSphere(FVector(3, 0, 0), 0.75f));
	CHECK(Cube.IntersectSphere(FVector::ZeroVector, 0.5f, bFullyContained));
	CHECK(bFullyContained);

	CHECK(Cube.IntersectTriangle(FVector(-5, 0, 0), FVector(5, 0.1, 0), FVector(5, -0.1, 0), bFullyContained));
	CHECK_FALSE(bFullyContained);
	CHECK_FALSE(Cube.IntersectTriangle(FVector(3, 0, 0), FVector(4, 1, 0), FVector(4, -1, 0), bFullyContained));

	CHECK(Cube.IntersectLineSegment(FVector(-5, 0, 0), FVector(5, 0, 0)));
	CHECK_FALSE(Cube.IntersectLineSegment(FVector(-5, 3, 0), FVector(5, 3, 0)));

	CHECK(Cube.DistanceTo(FVector(3, 0, 0)) == 2.0f);
	CHECK(Cube.DistanceTo(FVector::ZeroVector) == -1.0f);
}

TEST_CASE("RenderScene::ConvexVolume::ViewFrustumBounds", "[RenderScene][Smoke]")
{
	// Identity view: the camera looks down +Z with a 90 degree field of view and the near plane at 10.
	const FMatrix ViewProjection = FReversedZPerspectiveMatrix(UE_HALF_PI / 2.0, 1.0f, 1.0f, 10.0f);

	FConvexVolume WithNear;
	GetViewFrustumBounds(WithNear, ViewProjection, true);
	CHECK(WithNear.IntersectPoint(FVector(0, 0, 100)));
	CHECK_FALSE(WithNear.IntersectPoint(FVector(0, 0, 5)));
	CHECK_FALSE(WithNear.IntersectPoint(FVector(200, 0, 100)));
	CHECK_FALSE(WithNear.IntersectPoint(FVector(0, 0, -100)));

	FConvexVolume WithoutNear;
	GetViewFrustumBounds(WithoutNear, ViewProjection, false, false);
	CHECK(WithoutNear.Planes.Num() == WithNear.Planes.Num() - 1);
	CHECK(WithoutNear.IntersectPoint(FVector(0, 0, 5)));

	const FPlane FarPlane(0, 0, 1, 1000);
	FConvexVolume WithFar;
	GetViewFrustumBounds(WithFar, ViewProjection, FarPlane, true, true);
	CHECK(WithFar.Planes.Last() == FarPlane);
	CHECK(WithFar.IntersectPoint(FVector(0, 0, 100)));
	CHECK_FALSE(WithFar.IntersectPoint(FVector(0, 0, 2000)));
}

TEST_CASE("RenderScene::ConvexVolume::Serialize", "[RenderScene][Smoke]")
{
	using namespace UE::RenderScene::Private::ConvexVolumeTests;
	FConvexVolume Cube = MakeUnitCube();

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Cube;

	FConvexVolume Loaded;
	FMemoryReader Reader(Bytes);
	Reader << Loaded;

	CHECK(Loaded.Planes == Cube.Planes);
	CHECK(Loaded.PermutedPlanes == Cube.PermutedPlanes);
}

#endif // WITH_LOW_LEVEL_TESTS
