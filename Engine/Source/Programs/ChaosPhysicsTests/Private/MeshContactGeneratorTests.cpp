// Copyright Epic Games, Inc. All Rights Reserved.

// Regression test for UE-384762: FMeshContactGenerator's two-pass loop (bUseTwoPassLoop)
// can skip running narrow-phase against the triangle with the deepest penetration.
// The exact cause of this has not been investigated yet, but this test demonstrates this failure by simply re-ordering triangles.
// This could also be demonstrated by not running the two-pass loop.
//
// All of the values in this test were captured from a live run.
// 
// Note: Since this test fails right now, it requires the explicit opt-in of the tag [UE-384762].
#include "CoreMinimal.h"
#include "Chaos/Box.h"
#include "Chaos/Core.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/Rotation.h"
#include "Chaos/Collision/ContactPoint.h"
#include "Chaos/Collision/PBDCollisionConstraint.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Chaos/ImplicitObjectScaled.h"
#include "TestHarness.h"
#include "ScopedCVar.h"

#include <catch2/catch_test_spec.hpp>
#include <catch2/internal/catch_context.hpp>
#include <catch2/interfaces/catch_interfaces_config.hpp>
#include <sstream>

namespace Chaos
{
	namespace Collisions
	{
		// Forward declare this function for testing.
		void ConstructPlanarConvexTriMeshOneShotManifold(
			const FImplicitObject& Convex,
			const FRigidTransform3& ConvexTransform,
			const FImplicitObject& InMesh,
			const FRigidTransform3& MeshTransform,
			FPBDCollisionConstraint& Constraint);
	} // namespace Collisions
} // namespace Chaos

namespace Chaos::Tests
{
	// Checks if a given test tag was specified.
	static bool WasRunTagRequested(const TCHAR* Tag)
	{
		const Catch::IConfig* Config = Catch::getCurrentContext().getConfig();
		if (Config == nullptr)
		{
			return false;
		}
		std::ostringstream SpecStream;
		SpecStream << Config->testSpec();
		return FString(SpecStream.str().c_str()).Contains(Tag, ESearchCase::IgnoreCase);
	}

	static FTriangleMeshImplicitObject::ParticlesType MakeMeshParticles()
	{
		return FTriangleMeshImplicitObject::ParticlesType(
			{
				{ -16384.0000f, -16384.0000f,  1.00323070e-12f },
				{ -16384.0000f,  16384.0000f, -1.00323070e-12f },
				{  16384.0000f, -16384.0000f,  1.00323070e-12f },
				{  16384.0000f,  16384.0000f, -1.00323070e-12f },
			});
	}

	static FImplicitBox3 MakeConvexBox()
	{
		return FImplicitBox3(
			FVec3(-148.40968609570314, -138.71905517578125,   4.5614465243164091),
			FVec3( 237.21391009570311,  138.71905517578125, 128.27047667568360));
	}

	// Deepest manifold point of one run: its penetration and the mesh triangle it was attributed to.
	struct FDeepestContact
	{
		FReal Phi = TNumericLimits<FReal>::Max();
		int32 FaceIndex = INDEX_NONE;
		int32 NumManifoldPoints = 0;
	};

	// Run the box-vs-mesh manifold with the given triangle ordering; return the deepest (min-Phi) point + its FaceIndex.
	static FDeepestContact ComputeDeepestContact(const TArray<TVec3<int32>>& InIndices, const FRigidTransform3& BoxTransform)
	{
		FTriangleMeshImplicitObject::ParticlesType Particles = MakeMeshParticles();

		TArray<TVec3<int32>> Indices = InIndices;

		TArray<uint16> Materials;
		Materials.SetNum(Indices.Num());

		const FVec3 MeshScale = FVec3(2.24, 3.2, 3.2);
		const TRefCountPtr<FTriangleMeshImplicitObject> TriangleMesh(new FTriangleMeshImplicitObject(MoveTemp(Particles), MoveTemp(Indices), MoveTemp(Materials)));
		const FImplicitObjectPtr ScaledMesh = MakeImplicitObjectPtr<TImplicitObjectScaled<FTriangleMeshImplicitObject>>(TriangleMesh, MeshScale);
		REQUIRE(ScaledMesh.IsValid());

		const FImplicitBox3 Box = MakeConvexBox();
		const FRigidTransform3 MeshTransform = FRigidTransform3::Identity;

		FPBDCollisionConstraint Constraint;
		Constraint.SetCullDistance(FReal(27.815813064575195));

		Collisions::ConstructPlanarConvexTriMeshOneShotManifold(Box, BoxTransform, *ScaledMesh, MeshTransform, Constraint);

		FDeepestContact Result;
		Result.NumManifoldPoints = Constraint.NumManifoldPoints();
		// Find the deepest point
		for (int32 PointIndex = 0; PointIndex < Constraint.NumManifoldPoints(); ++PointIndex)
		{
			const FContactPointf& ContactPoint = Constraint.GetManifoldPoint(PointIndex).ContactPoint;
			if (FReal(ContactPoint.Phi) < Result.Phi)
			{
				Result.Phi = FReal(ContactPoint.Phi);
				Result.FaceIndex = ContactPoint.FaceIndex;
			}
		}
		return Result;
	}

	TEST_CASE("MeshContactGeneratorTests - Two-pass loop must not skip the deepest-penetrating triangle", "[Chaos][Collision][UE-384762]")
	{
		// Opt-in: skip unless the run named [UE-384762] (see file header).
		if (!WasRunTagRequested(TEXT("UE-384762")))
		{
			SKIP("UE-384762 repro is opt-in; name the [UE-384762] tag in the test spec (e.g. \"[UE-384762]\") to run it.");
		}

		// Pin collision CVars this repro depends on.
		FCVarScopeGuard<bool> PinOptimizedLoop(TEXT("p.Chaos.Collision.EnableMeshManifoldOptimizedLoopTriMesh"), true);
		FCVarScopeGuard<bool> PinSortByPhi(TEXT("p.Chaos.Collision.ConvexTriMeshSortByPhi"), false);
		FCVarScopeGuard<bool> PinSortByDistance(TEXT("p.Chaos.Collision.ConvexTriMeshSortByDistance"), false);

		const TVec3<int32> TriangleA(1, 0, 2);
		const TVec3<int32> TriangleB(2, 3, 1);

		const FRigidTransform3 BoxTransform(
			FVec3(53.503999999999998, 18.240000000000002, 122.33600000000001),
			FRotation3::FromElements(
				FReal(0.98348623514175415),
				FReal(0.0026599999982863665),
				FReal(-0.14795999228954315),
				FReal(0.10418999940156937)));

		// Same geometry, only the triangle listing order differs.
		TArray<TVec3<int32>> IndicesAB;
		IndicesAB.Add(TriangleA);
		IndicesAB.Add(TriangleB);

		TArray<TVec3<int32>> IndicesBA;
		IndicesBA.Add(TriangleB);
		IndicesBA.Add(TriangleA);

		const FDeepestContact DeepestAB = ComputeDeepestContact(IndicesAB, BoxTransform);
		const FDeepestContact DeepestBA = ComputeDeepestContact(IndicesBA, BoxTransform);

		CAPTURE(DeepestAB.Phi, DeepestAB.FaceIndex, DeepestAB.NumManifoldPoints);
		CAPTURE(DeepestBA.Phi, DeepestBA.FaceIndex, DeepestBA.NumManifoldPoints);

		// Do a quick check to make sure both orderings produce a manifold and at least one has a genuine penetration.
		REQUIRE(DeepestAB.NumManifoldPoints > 0);
		REQUIRE(DeepestBA.NumManifoldPoints > 0);
		REQUIRE(FMath::Min(DeepestAB.Phi, DeepestBA.Phi) < FReal(0));

		// In the current bug, the first test (IndicesAB) will skip checking the second triangle, producing a result with only a positive PHI.
		// When re-ordering, we don't have this issue and correctly get a negative phi (penetration).
		// Buggy: AB ~ +5.39 (deep contact skipped) vs BA ~ -95.02. Fixed: both ~ -95.02.
		CHECK(FMath::IsNearlyEqual(DeepestAB.Phi, DeepestBA.Phi, FReal(1.0)));

		// The deepest contact belongs to TriangleB (index 1 in [A,B], index 0 in [B,A]).
		CHECK(DeepestAB.FaceIndex == 1);
		CHECK(DeepestBA.FaceIndex == 0);
	}
} // namespace Chaos::Tests
