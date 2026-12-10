// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Chaos/Sphere.h"
#include "Chaos/Collision/ContactPoint.h"
#include "Chaos/Collision/PBDCollisionConstraint.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Chaos/ImplicitObjectScaled.h"
#include "Misc/ScopedCVar.h"
#include "TestHarness.h"
#include "ScopedCVar.h"

#include <catch2/catch_test_spec.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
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

		void ConstructQuadraticConvexTriMeshOneShotManifold(
			const FImplicitObject& Quadratic,
			const FRigidTransform3& QuadraticTransform,
			const FImplicitObject& TriangleMesh,
			const FRigidTransform3& TriMeshTransform,
			const FReal Dt,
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

	// Two triangles meeting along the Y axis (the crease) with their faces tilted by Rise over 200 cm. Positive Rise
	// makes a valley (the surface folds towards its normals), negative Rise a ridge. A sphere whose centre has moved
	// past the crease has, on the face it left, the crease as its closest point: an edge contact whose narrow-phase
	// normal points from the crease to the centre.
	namespace
	{
		struct FCreaseContact
		{
			FVec3f Normal = FVec3f(0);
			FVec3f SpherePoint = FVec3f(0);
			FVec3f MeshPoint = FVec3f(0);
			FRealSingle Phi = 0;
		};

		static TArray<FCreaseContact> ComputeCreaseContacts(const FReal Rise, const FReal SphereX, const FReal SphereZ, const FReal SphereRadius)
		{
			FTriangleMeshImplicitObject::ParticlesType Particles(
				{
					{ 0.f, -200.f, 0.f },
					{ 0.f,  200.f, 0.f },
					{ -200.f, 0.f, float(Rise) },
					{  200.f, 0.f, float(Rise) },
				});
			// Counter-clockwise seen from above so that the face normals point up, towards the sphere
			TArray<TVec3<int32>> Indices = { { 0, 1, 2 }, { 1, 0, 3 } };
			TArray<uint16> Materials;
			Materials.SetNum(Indices.Num());
			const TRefCountPtr<FTriangleMeshImplicitObject> TriangleMesh(new FTriangleMeshImplicitObject(MoveTemp(Particles), MoveTemp(Indices), MoveTemp(Materials)));

			const FImplicitSphere3 Sphere(FVec3(0), SphereRadius);
			const FRigidTransform3 SphereTransform(FVec3(SphereX, 0, SphereZ), FRotation3::FromIdentity());

			FPBDCollisionConstraint Constraint;
			Constraint.SetCullDistance(FReal(10));
			Collisions::ConstructQuadraticConvexTriMeshOneShotManifold(Sphere, SphereTransform, *TriangleMesh, FRigidTransform3::Identity, FReal(1.0 / 60.0), Constraint);

			TArray<FCreaseContact> Result;
			for (int32 PointIndex = 0; PointIndex < Constraint.NumManifoldPoints(); ++PointIndex)
			{
				const FContactPointf& ContactPoint = Constraint.GetManifoldPoint(PointIndex).ContactPoint;
				FCreaseContact& Contact = Result.AddDefaulted_GetRef();
				Contact.Normal = ContactPoint.ShapeContactNormal;
				Contact.SpherePoint = ContactPoint.ShapeContactPoints[0];
				Contact.MeshPoint = ContactPoint.ShapeContactPoints[1];
				Contact.Phi = ContactPoint.Phi;
			}
			return Result;
		}

		// The contact on the face the sphere has left (its normal tilts towards +x, the side the centre is on)
		static const FCreaseContact* FindLeftFaceContact(const TArray<FCreaseContact>& Contacts)
		{
			for (const FCreaseContact& Contact : Contacts)
			{
				if (Contact.Normal.X > 0)
				{
					return &Contact;
				}
			}
			return nullptr;
		}
	}

	TEST_CASE("MeshContactGeneratorTests - Concave edge contacts within the face threshold take the face normal when enabled", "[Chaos][Collision][MeshContactGenerator][unit]")
	{
		const FReal SphereRadius = 50;
		const FRealSingle Tolerance = FRealSingle(1.e-5);

		// A nearly flat valley: faces 0.29 degrees off horizontal. The centre sits 0.5 cm past the crease, so on the left
		// face the crease is the closest point and the centre-to-crease normal is 0.58 degrees off vertical: within the
		// face threshold of the left face normal (0.29 degrees) and outside the two-normal wedge.
		const FReal Rise = 1;
		const FReal SphereX = 0.5;
		const FReal SphereZ = 49;
		const FRealSingle LeftFaceNormalX = FRealSingle(1.0 / FMath::Sqrt(1.0 + 200.0 * 200.0));
		const FRealSingle RawNormalX = FRealSingle(SphereX / FMath::Sqrt(SphereX * SphereX + SphereZ * SphereZ));

		SECTION("Disabled: the near-face centre-to-crease normal is kept")
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.MeshContactGenerator.ConcaveEdgeNormalsUseFace"), false);
			const TArray<FCreaseContact> Contacts = ComputeCreaseContacts(Rise, SphereX, SphereZ, SphereRadius);
			REQUIRE(Contacts.Num() == 2);
			const FCreaseContact* Left = FindLeftFaceContact(Contacts);
			REQUIRE(Left != nullptr);
			CHECK_THAT(Left->Normal.X, Catch::Matchers::WithinAbs(RawNormalX, Tolerance));
		}

		SECTION("Enabled: the contact takes the left face normal, keeps its sphere point and re-projects the mesh point")
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.MeshContactGenerator.ConcaveEdgeNormalsUseFace"), true);
			const TArray<FCreaseContact> Contacts = ComputeCreaseContacts(Rise, SphereX, SphereZ, SphereRadius);
			REQUIRE(Contacts.Num() == 2);
			const FCreaseContact* Left = FindLeftFaceContact(Contacts);
			REQUIRE(Left != nullptr);
			CHECK_THAT(Left->Normal.X, Catch::Matchers::WithinAbs(LeftFaceNormalX, Tolerance));

			// The sphere point (sphere space) is the narrow-phase one: minus the radius along the centre-to-crease direction
			const FRealSingle RawNormalZ = FRealSingle(SphereZ / FMath::Sqrt(SphereX * SphereX + SphereZ * SphereZ));
			CHECK_THAT(Left->SpherePoint.X, Catch::Matchers::WithinAbs(-SphereRadius * RawNormalX, 1.e-3));
			CHECK_THAT(Left->SpherePoint.Z, Catch::Matchers::WithinAbs(-SphereRadius * RawNormalZ, 1.e-3));
			// The mesh point (mesh space, identity here) is the world sphere point re-projected along the new normal
			const FVec3f WorldSpherePoint = FVec3f(float(SphereX), 0.f, float(SphereZ)) + Left->SpherePoint;
			const FVec3f ExpectedMeshPoint = WorldSpherePoint - Left->Phi * Left->Normal;
			CHECK_THAT(Left->MeshPoint.X, Catch::Matchers::WithinAbs(ExpectedMeshPoint.X, Tolerance));
			CHECK_THAT(Left->MeshPoint.Z, Catch::Matchers::WithinAbs(ExpectedMeshPoint.Z, Tolerance));
			// The separation is the crease distance minus the radius, unchanged by the re-projection
			CHECK_THAT(Left->Phi, Catch::Matchers::WithinAbs(FMath::Sqrt(SphereX * SphereX + SphereZ * SphereZ) - SphereRadius, 1.e-3));
		}

		SECTION("Steep valley, centre well past the crease: the normal is outside the wedge and snaps to the face in both modes")
		{
			const FRealSingle SteepLeftNormalX = FRealSingle(100.0 / FMath::Sqrt(100.0 * 100.0 + 200.0 * 200.0));
			for (const bool bEnabled : { false, true })
			{
				FScopedCVar<bool> Scope(TEXT("p.Chaos.MeshContactGenerator.ConcaveEdgeNormalsUseFace"), bEnabled);
				const TArray<FCreaseContact> Contacts = ComputeCreaseContacts(100, 30, 45, SphereRadius);
				REQUIRE(Contacts.Num() == 2);
				const FCreaseContact* Left = FindLeftFaceContact(Contacts);
				REQUIRE(Left != nullptr);
				CHECK_THAT(Left->Normal.X, Catch::Matchers::WithinAbs(SteepLeftNormalX, Tolerance));
			}
		}

		SECTION("Ridge (convex), enabled: one edge contact whose centre-to-crest normal is inside the wedge and kept")
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.MeshContactGenerator.ConcaveEdgeNormalsUseFace"), true);
			const TArray<FCreaseContact> Contacts = ComputeCreaseContacts(-100, 0, 49, SphereRadius);
			REQUIRE(Contacts.Num() == 1);
			CHECK_THAT(Contacts[0].Normal.X, Catch::Matchers::WithinAbs(0.0, Tolerance));
			CHECK_THAT(Contacts[0].Normal.Z, Catch::Matchers::WithinAbs(1.0, Tolerance));
		}
	}
} // namespace Chaos::Tests
