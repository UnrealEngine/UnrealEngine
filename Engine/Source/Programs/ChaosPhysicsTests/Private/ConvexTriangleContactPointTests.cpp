// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/Box.h"
#include "Chaos/Collision/ContactPoint.h"
#include "Chaos/Collision/ConvexContactPoint.h"
#include "Chaos/Collision/ConvexTriangleContactPoint.h"
#include "Chaos/Collision/MeshContactGenerator.h"
#include "Chaos/CollisionResolutionTypes.h"
#include "Chaos/Core.h"
#include "Chaos/Triangle.h"
#include "Misc/ScopedCVar.h"
#include "TestHarness.h"

#include <catch2/catch_test_spec.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

namespace Chaos::Tests
{
	namespace
	{
		const FReal CullDistance = 5;

		FImplicitBox3 MakeBox() { return FImplicitBox3(FVec3(-50, -50, -50), FVec3(50, 50, 50)); }

		// A large triangle whose plane passes through z = -46 at x = 0 and rises 0.05 per cm in x (2.9 degrees): the
		// box's bottom vertices at x = +50 are the deepest (6.5 cm), those at x = -50 the shallowest (1.5 cm), a spread
		// well beyond the 0.1 cm tie band.
		FTriangle MakeTiltedTriangle()
		{
			const auto PlaneZ = [](const FReal X) { return FReal(-46) + FReal(0.05) * X; };
			return FTriangle(FVec3(-300, -300, PlaneZ(-300)), FVec3(300, -300, PlaneZ(300)), FVec3(0, 300, PlaneZ(0)));
		}

		// A horizontal triangle 1 cm inside the bottom face, offset so its centroid (100, 100) lies under one box quadrant:
		// every clipped vertex is equally deep and the tie-break must pick the vertex nearest the centroid.
		FTriangle MakeParallelTriangle()
		{
			return FTriangle(FVec3(-200, -200, -49), FVec3(400, -200, -49), FVec3(100, 700, -49));
		}

		// The default convex-trimesh path (mode 1): SAT plus face clipping
		FContactPointManifold BuildClippedManifold(const bool bSingleContactPoint)
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.Collision.ConvexTriangleSingleContactPoint"), bSingleContactPoint);
			const FImplicitBox3 Box = MakeBox();
			const FTriangle Triangle = MakeTiltedTriangle();
			FContactPointManifold Manifold;
			ConstructConvexTriangleOneShotManifold2(Box, Triangle, CullDistance, Manifold);
			return Manifold;
		}

		// The closest-feature path (mode 2 and the MACD path): GJK/SAT closest feature, then face clipping
		FContactPointManifold BuildClosestFeatureManifold(const bool bSingleContactPoint)
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.Collision.ConvexTriangleSingleContactPoint"), bSingleContactPoint);
			const FImplicitBox3 Box = MakeBox();
			const FTriangle Triangle = MakeTiltedTriangle();
			const FVec3 TriangleNormal = Triangle.GetNormal();

			Private::FConvexContactPoint ClosestContact;
			REQUIRE(Private::FindClosestFeatures(Box, Triangle, TriangleNormal, FVec3(0), CullDistance, ClosestContact));

			FContactPointManifold Manifold;
			Private::ConvexTriangleManifoldFromContact(Box, Triangle, TriangleNormal, ClosestContact, CullDistance, Manifold);
			return Manifold;
		}

		void CheckSinglePointIsTheDeepest(const FContactPointManifold& DefaultManifold, const FContactPointManifold& SingleManifold)
		{
			REQUIRE(DefaultManifold.Num() > 1);
			for (int32 Index = 0; Index < DefaultManifold.Num(); ++Index)
			{
				CHECK(DefaultManifold[Index].Phi < 0);
			}

			REQUIRE(SingleManifold.Num() == 1);
			FReal DeepestPhi = TNumericLimits<FReal>::Max();
			for (int32 Index = 0; Index < DefaultManifold.Num(); ++Index)
			{
				DeepestPhi = FMath::Min(DeepestPhi, DefaultManifold[Index].Phi);
			}
			CHECK(SingleManifold[0].Phi < 0);
			CHECK_THAT(SingleManifold[0].Phi, Catch::Matchers::WithinAbs(DeepestPhi, 1.e-3));
			CHECK_THAT(FVec3::DotProduct(SingleManifold[0].ShapeContactNormal, DefaultManifold[0].ShapeContactNormal), Catch::Matchers::WithinAbs(1.0, 1.e-6));

			// The point pair sits on the normal line, separated by Phi
			const FVec3 Delta = SingleManifold[0].ShapeContactPoints[0] - SingleManifold[0].ShapeContactPoints[1];
			CHECK_THAT(FVec3::DotProduct(Delta, SingleManifold[0].ShapeContactNormal), Catch::Matchers::WithinAbs(SingleManifold[0].Phi, 1.e-3));
		}
	}

	TEST_CASE("ConvexTriangleContactPointTests - One contact point per triangle, the deepest, when enabled", "[Chaos][Collision][ConvexTriangle][unit]")
	{
		SECTION("SAT clipping path (the default mode): several clipped points by default, the deepest alone when enabled")
		{
			CheckSinglePointIsTheDeepest(BuildClippedManifold(false), BuildClippedManifold(true));
		}

		SECTION("SAT clipping path, face parallel to the triangle: the tied vertex nearest the triangle centroid is emitted")
		{
			const FImplicitBox3 Box = MakeBox();
			const FTriangle Triangle = MakeParallelTriangle();
			const FVec3 Centroid = Triangle.GetCentroid();

			FContactPointManifold DefaultManifold;
			{
				FScopedCVar<bool> Scope(TEXT("p.Chaos.Collision.ConvexTriangleSingleContactPoint"), false);
				ConstructConvexTriangleOneShotManifold2(Box, Triangle, CullDistance, DefaultManifold);
			}
			FContactPointManifold SingleManifold;
			{
				FScopedCVar<bool> Scope(TEXT("p.Chaos.Collision.ConvexTriangleSingleContactPoint"), true);
				ConstructConvexTriangleOneShotManifold2(Box, Triangle, CullDistance, SingleManifold);
			}

			REQUIRE(DefaultManifold.Num() > 1);
			REQUIRE(SingleManifold.Num() == 1);
			CHECK_THAT(SingleManifold[0].Phi, Catch::Matchers::WithinAbs(-1.0, 1.e-3));

			// Nearest to the centroid among the default set, measured on the triangle-side points
			FReal NearestDistanceSq = TNumericLimits<FReal>::Max();
			for (int32 Index = 0; Index < DefaultManifold.Num(); ++Index)
			{
				NearestDistanceSq = FMath::Min(NearestDistanceSq, (DefaultManifold[Index].ShapeContactPoints[1] - Centroid).SizeSquared());
			}
			CHECK_THAT((SingleManifold[0].ShapeContactPoints[1] - Centroid).SizeSquared(), Catch::Matchers::WithinAbs(NearestDistanceSq, 1.e-3));
		}

		SECTION("Closest-feature path: the clipped set by default, the closest feature alone when enabled")
		{
			CheckSinglePointIsTheDeepest(BuildClosestFeatureManifold(false), BuildClosestFeatureManifold(true));
		}
	}

	namespace
	{
		// Two triangles forming a 400 cm square at z = -49, split along its diagonal so a 100 cm box at the origin overlaps
		// both; the vertex indices are shared so the generator sees the common edge. The second triangle's far vertex can be
		// raised to take it off the first one's plane.
		void CollectFloorTriangles(Private::FMeshContactGenerator& Generator, const FReal SecondTriangleFarVertexZ, const FRotation3& FloorRotation = FRotation3::Identity)
		{
			const FVec3 A = FloorRotation * FVec3(-200, -200, -49);
			const FVec3 B = FloorRotation * FVec3(200, -200, -49);
			const FVec3 C = FloorRotation * FVec3(200, 200, -49);
			const FVec3 D = FloorRotation * FVec3(-200, 200, SecondTriangleFarVertexZ);
			Generator.BeginCollect(2);
			Generator.AddTriangle(FTriangle(A, B, C), 0, 0, 1, 2);
			Generator.AddTriangle(FTriangle(A, C, D), 1, 0, 2, 3);
			Generator.EndCollect();
		}

		// One point per triangle, as the mesh drivers produce with the single-point cvar enabled
		void GenerateBoxContacts(const FImplicitBox3& Box, Private::FMeshContactGenerator& Generator)
		{
			Generator.GenerateMeshContacts([&Box](Private::FMeshContactGenerator& InGenerator, const int32 TriangleIndex)
			{
				FContactPointManifold Manifold;
				ConstructConvexTriangleOneShotManifold2(Box, InGenerator.GetTriangle(TriangleIndex), CullDistance, Manifold);
				InGenerator.AddTriangleContacts(TriangleIndex, MakeArrayView(Manifold));
			});
		}
	}

	TEST_CASE("ConvexTriangleContactPointTests - Coplanar triangles collapse to one support-vertex contact", "[Chaos][Collision][ConvexTriangle][unit]")
	{
		FScopedCVar<bool> SinglePointScope(TEXT("p.Chaos.Collision.ConvexTriangleSingleContactPoint"), true);
		const FImplicitBox3 Box = MakeBox();
		const auto& SupportFn = [&Box](const FVec3& Direction)
		{
			int32 VertexIndex = INDEX_NONE;
			return Box.Support(Direction, FReal(0), VertexIndex);
		};

		SECTION("Coplanar triangles: one point per triangle before the collapse, the support vertex alone after it")
		{
			const Private::FMeshContactGeneratorSettings Settings;
			Private::FMeshContactGenerator Generator(Settings);
			CollectFloorTriangles(Generator, -49);
			GenerateBoxContacts(Box, Generator);
			REQUIRE(Generator.GetContactPoints().Num() == 2);

			CHECK(Generator.CollapseCoplanarContacts(SupportFn, CullDistance));
			Generator.ProcessGeneratedContacts(FRigidTransform3::Identity, FRigidTransform3::Identity);

			const TArrayView<const FContactPoint> Contacts = Generator.GetContactPoints();
			REQUIRE(Contacts.Num() == 1);
			// The support vertex against the plane normal (0,0,1) is the (+,+,-) corner: a zero direction component selects the maximum
			CHECK_THAT(Contacts[0].Phi, Catch::Matchers::WithinAbs(-1.0, 1.e-3));
			CHECK(Contacts[0].ShapeContactNormal.Equals(FVec3(0, 0, 1), 1.e-6));
			CHECK(Contacts[0].ShapeContactPoints[0].Equals(FVec3(50, 50, -50), 1.e-3));
			CHECK(Contacts[0].ShapeContactPoints[1].Equals(FVec3(50, 50, -49), 1.e-3));
			CHECK(Contacts[0].ContactType == EContactPointType::VertexPlane);
		}

		SECTION("Coplanar triangles under a tilted face: the deepest corner alone, whatever normals the triangles reported")
		{
			// The floor tilts one degree about Y, so the box's -X corners are deepest; the triangle the deepest corner is not
			// over sees the box face a degree off its own plane and may report the face normal instead of the plane normal.
			const FRotation3 FloorRotation = FRotation3::FromAxisAngle(FVec3(0, 1, 0), FMath::DegreesToRadians(1.0));
			const FVec3 PlaneN = FloorRotation * FVec3(0, 0, 1);
			const FVec3 PlaneX = FloorRotation * FVec3(-200, -200, -49);

			const Private::FMeshContactGeneratorSettings Settings;
			Private::FMeshContactGenerator Generator(Settings);
			CollectFloorTriangles(Generator, -49, FloorRotation);
			GenerateBoxContacts(Box, Generator);
			REQUIRE(Generator.GetContactPoints().Num() == 2);

			CHECK(Generator.CollapseCoplanarContacts(SupportFn, CullDistance));
			Generator.ProcessGeneratedContacts(FRigidTransform3::Identity, FRigidTransform3::Identity);

			const TArrayView<const FContactPoint> Contacts = Generator.GetContactPoints();
			REQUIRE(Contacts.Num() == 1);
			const FVec3 ExpectedSupport = SupportFn(-PlaneN);
			CHECK(ExpectedSupport.Equals(FVec3(-50, 50, -50), 1.e-6));
			CHECK(Contacts[0].ShapeContactPoints[0].Equals(ExpectedSupport, 1.e-3));
			CHECK(Contacts[0].ShapeContactNormal.Equals(PlaneN, 1.e-6));
			CHECK_THAT(Contacts[0].Phi, Catch::Matchers::WithinAbs(FVec3::DotProduct(ExpectedSupport - PlaneX, PlaneN), 1.e-3));
		}

		SECTION("Single-precision support direction: the face-parallel tie follows the rotation's single-precision residues")
		{
			// A box pitched nose-down by 90 degrees, with the small residual components a single-precision, quantized
			// rotation carries. In double precision the world down direction in the box frame has a small negative Z
			// component (1 - 2 * 0.70710683^2 is 6e-8 above zero), so the box would pick its -Z face; in single precision
			// the same product rounds to exactly one and the tie resolves to +Z.
			const FRotation3 Rotation = FRotation3(FQuat(0.0000027, 0.70710683, 0.0000027, 0.70710683).GetNormalized());
			const FRigidTransform3 BoxTransform(FVec3(0), Rotation);
			const FVec3 DownInBox = Rotation.UnrotateVector(FVec3(0, 0, -1));

			const FVec3 SinglePrecisionDirection = Private::SinglePrecisionSupportDirection(BoxTransform, DownInBox);
			CHECK(SinglePrecisionDirection.X > 0.99);
			CHECK(SinglePrecisionDirection.Y < 0);
			CHECK(SinglePrecisionDirection.Z >= 0);

			int32 VertexIndex = INDEX_NONE;
			const FVec3 Corner = Box.Support(SinglePrecisionDirection, FReal(0), VertexIndex);
			CHECK(Corner.Equals(FVec3(50, -50, 50), 1.e-6));
		}

		SECTION("Triangles on different planes keep their own points")
		{
			const Private::FMeshContactGeneratorSettings Settings;
			Private::FMeshContactGenerator Generator(Settings);
			CollectFloorTriangles(Generator, -29);
			GenerateBoxContacts(Box, Generator);
			const int32 NumContactsBefore = Generator.GetContactPoints().Num();
			REQUIRE(NumContactsBefore == 2);

			CHECK_FALSE(Generator.CollapseCoplanarContacts(SupportFn, CullDistance));
			CHECK(Generator.GetContactPoints().Num() == NumContactsBefore);
		}

		SECTION("A convex behind a one-sided region is not collapsed: its back-facing contacts are left for the back-face cull")
		{
			// The same quad 1 cm below the box's top face, so the box sits on the back side of the triangles' normal (0,0,1)
			const Private::FMeshContactGeneratorSettings Settings;
			Private::FMeshContactGenerator Generator(Settings);
			Generator.BeginCollect(2);
			Generator.AddTriangle(FTriangle(FVec3(-200, -200, 49), FVec3(200, -200, 49), FVec3(200, 200, 49)), 0, 0, 1, 2);
			Generator.AddTriangle(FTriangle(FVec3(-200, -200, 49), FVec3(200, 200, 49), FVec3(-200, 200, 49)), 1, 0, 2, 3);
			Generator.EndCollect();
			GenerateBoxContacts(Box, Generator);
			const int32 NumContactsBefore = Generator.GetContactPoints().Num();
			REQUIRE(NumContactsBefore > 0);
			for (const FContactPoint& Contact : Generator.GetContactPoints())
			{
				// The narrowphase separates the box downward, against the triangles' normal
				REQUIRE(Contact.ShapeContactNormal.Z < 0);
			}

			CHECK_FALSE(Generator.CollapseCoplanarContacts(SupportFn, CullDistance));
			CHECK(Generator.GetContactPoints().Num() == NumContactsBefore);

			// The back-face cull then drops all of them; nothing pushes the box up through the plane
			Generator.ProcessGeneratedContacts(FRigidTransform3::Identity, FRigidTransform3::Identity);
			CHECK(Generator.GetContactPoints().Num() == 0);
		}
	}
} // namespace Chaos::Tests
