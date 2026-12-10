// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CoreMinimal.h"
#include "ChaosTestHarness.h"
#include "ChaosTestScene.h"
#include <catch2/matchers/catch_matchers_all.hpp>

#include "Chaos/Box.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/Convex.h"
#include "Chaos/ImplicitFwd.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/Sphere.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Chaos/Collision/CollisionFilter.h"
#include "Chaos/Collision/ContactPointsMiscShapes.h"
#include "Chaos/Collision/PBDCollisionConstraint.h"
#include "Chaos/PBDCollisionConstraints.h"
#include "Chaos/PBDRigidsEvolution.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"

//
// Box margin collision tests.
//
// A Chaos box/convex stores a core shape shrunk inwards by its margin and re-expands by the
// margin during collision detection (shrink-and-round). The net effect is zero on flat faces but
// rounds edges/corners by radius == margin. The box-vs-sphere cases call the narrowphase contact
// function directly (the margin logic lives there); the box-vs-convex/trimesh cases run the solver
// where a settled rest position is the clearest signal.
//

namespace Chaos
{
	//using namespace Chaos;
	//using namespace Chaos::LowLevelTest;

	// Margin under test. Large relative to typical use so the rounded-corner geometry is well
	// outside floating point noise and any margin bug produces an unmistakable Phi difference.
	constexpr FReal TestMargin = 10.0;

	// Deepest (most negative Phi) manifold-point separation on a constraint.
	float GetDeepestPhi(const FPBDCollisionConstraint& Constraint)
	{
		float DeepestPhi = TNumericLimits<float>::Max();
		for (int32 PointIndex = 0; PointIndex < Constraint.NumManifoldPoints(); ++PointIndex)
		{
			DeepestPhi = FMath::Min(DeepestPhi, Constraint.GetManifoldPoint(PointIndex).ContactPoint.Phi);
		}
		return DeepestPhi;
	}

	// Adds a static triangle-mesh floor (top surface at Z=0) to the scene's solver. The harness Add*
	// helpers always compute mass properties, which asserts on an open triangle mesh, so the floor
	// is built and registered directly as a static particle.
	//
	// The mesh is a thin slab rather than a single flat sheet on purpose: a perfectly flat sheet is
	// flushed into the spatial tree with a zero-thickness AABB in Z, so objects above it never
	// generate broadphase pairs and fall straight through. The slab's real Z extent avoids that.
	FSingleParticlePhysicsProxy* AddStaticTrimeshFloor(LowLevelTest::FChaosTestScene& Scene)
	{
		const FRealSingle Span = 5000.0f;
		// Deep enough that a body cannot punch through the top triangles into the back faces in a
		// single uncaught tick (which would let it sink past the restoring contact).
		const FRealSingle Thickness = 200.0f;
		FTriangleMeshImplicitObject::ParticlesType FloorParticles(
			{
				{ -Span, -Span, 0.0f }, {  Span, -Span, 0.0f }, {  Span,  Span, 0.0f }, { -Span,  Span, 0.0f },        // top (Z=0)
				{ -Span, -Span, -Thickness }, {  Span, -Span, -Thickness }, {  Span,  Span, -Thickness }, { -Span,  Span, -Thickness },  // bottom
			});

		TArray<TVec3<int32>> FloorIndices;
		FloorIndices.Emplace(0, 1, 2);   // top, +Z normal (the rest surface)
		FloorIndices.Emplace(0, 2, 3);
		FloorIndices.Emplace(4, 6, 5);   // bottom, -Z normal
		FloorIndices.Emplace(4, 7, 6);

		TArray<uint16> FloorMaterials;
		FloorMaterials.Init(0, FloorIndices.Num());

		FImplicitObjectPtr FloorGeom(new FTriangleMeshImplicitObject(MoveTemp(FloorParticles), MoveTemp(FloorIndices), MoveTemp(FloorMaterials)));

		FSingleParticlePhysicsProxy* Floor = FSingleParticlePhysicsProxy::Create(FGeometryParticle::CreateParticle());
		FRigidBodyHandle_External& FloorGT = Floor->GetGameThreadAPI();
		FloorGT.SetGeometry(FloorGeom);
		FloorGT.SetX(FVec3(0));

		// Match the filter the harness applies to its own bodies so the two block-collide.
		const EFilterFlags FilterFlags = EFilterFlags::SimpleCollision | EFilterFlags::ContactNotify | EFilterFlags::ModifyContacts;
		const Filter::FShapeFilterData ShapeFilter = Filter::FShapeFilterBuilder::BuildBlockAll(FilterFlags);
		for (int32 ShapeIndex = 0; ShapeIndex < FloorGT.ShapesArray().Num(); ++ShapeIndex)
		{
			FloorGT.SetShapeSimCollisionEnabled(ShapeIndex, true);
			FloorGT.SetShapeQueryCollisionEnabled(ShapeIndex, true);
			FloorGT.SetShapeFilterData(ShapeIndex, ShapeFilter);
			// Triangle-mesh shapes are rejected by the simple-collision filter unless complex-as-simple.
			FloorGT.SetShapeCollisionTraceType(ShapeIndex, EChaosCollisionTraceFlag::Chaos_CTF_UseComplexAsSimple);
		}

		Scene.GetSolver()->RegisterObject(Floor);
		return Floor;
	}

	namespace LowLevelTest
	{
		//
		// A sphere pressed into a box corner must collide against the rounded corner (a sphere of
		// radius == margin centred on the inset core vertex), not the sharp outer vertex. This exercises
		// the margin-aware path, which is opt-in (p.Chaos.Collision.SphereBoxMarginAware, default false),
		// so the test enables it explicitly.
		//
		// The contact-point function is called directly rather than through a solver tick: the margin
		// logic lives entirely in SphereBoxContactPoint, so this isolates exactly what is under test and
		// avoids the cost and numerical noise of building/ticking a scene.
		//
		TEST_CASE("ChaosBoxMargin_BoxVsSphere_RoundedCorner", "[Chaos][Collision][Margin][unit]")
		{
			const FReal HalfExtent = 50.0;
			const FReal SphereRadius = 20.0;
			const FReal Overlap = 5.0;

			// Box of outer half-extent HalfExtent with a rounded-corner margin.
			const FImplicitBox3 Box(FVec3(-HalfExtent), FVec3(HalfExtent), TestMargin);

			// The rounded corner is centred on the inset core vertex, not the sharp outer corner. Push the
			// sphere centre along the corner diagonal so its surface penetrates the rounded corner by
			// Overlap: distance(centre, inset vertex) == margin + radius - overlap.
			const FVec3 InsetVertex(HalfExtent - TestMargin);
			const FVec3 Diagonal = FVec3(1, 1, 1).GetSafeNormal();
			const FVec3 SphereCentre = InsetVertex + Diagonal * (TestMargin + SphereRadius - Overlap);
			const FSphere Sphere(SphereCentre, SphereRadius);

			// Enable the margin-aware path for this test (it is off by default).
			IConsoleVariable* MarginAwareCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.SphereBoxMarginAware"));
			REQUIRE(MarginAwareCVar != nullptr);
			const bool bOriginalMarginAware = MarginAwareCVar->GetBool();
			MarginAwareCVar->Set(TEXT("1"));
			ON_SCOPE_EXIT{ MarginAwareCVar->Set(bOriginalMarginAware ? TEXT("1") : TEXT("0")); };

			// Identity transforms => box-space results are also world-space.
			const FContactPoint Contact = SphereBoxContactPoint(Sphere, FRigidTransform3::Identity, Box, FRigidTransform3::Identity);

			// Rounded corner => separation measured to the inset vertex (sphere-vs-sphere) => Phi == -Overlap.
			// A sharp/unmargined corner would report distance to the outer vertex (~ -12.3 here) instead.
			CAPTURE(Contact.Phi);
			CHECK_THAT(Contact.Phi, Catch::Matchers::WithinAbs(-Overlap, 0.5));

			// The contact normal must run along the body diagonal (each |component| == 1/sqrt(3)).
			const FVec3 AbsNormal = Contact.ShapeContactNormal.GetAbs();
			const FReal InvRoot3 = 1.0 / FMath::Sqrt(3.0);
			CAPTURE(AbsNormal.X, AbsNormal.Y, AbsNormal.Z);
			CHECK_THAT(AbsNormal.X, Catch::Matchers::WithinAbs(InvRoot3, 0.05));
			CHECK_THAT(AbsNormal.Y, Catch::Matchers::WithinAbs(InvRoot3, 0.05));
			CHECK_THAT(AbsNormal.Z, Catch::Matchers::WithinAbs(InvRoot3, 0.05));
		}

		//
		// With the margin-aware path disabled, box-vs-sphere falls back to the legacy behaviour: separation
		// is measured to the sharp outer vertex and the box margin is ignored at the corner. Confirms the
		// CVar selects between the two paths.
		//
		TEST_CASE("ChaosBoxMargin_BoxVsSphere_LegacySharpCorner", "[Chaos][Collision][Margin][unit]")
		{
			const FReal HalfExtent = 50.0;
			const FReal SphereRadius = 20.0;
			const FReal Overlap = 5.0;

			const FImplicitBox3 Box(FVec3(-HalfExtent), FVec3(HalfExtent), TestMargin);
			const FVec3 InsetVertex(HalfExtent - TestMargin);
			const FVec3 Diagonal = FVec3(1, 1, 1).GetSafeNormal();
			const FVec3 SphereCentre = InsetVertex + Diagonal * (TestMargin + SphereRadius - Overlap);
			const FSphere Sphere(SphereCentre, SphereRadius);

			// Select the legacy (sharp-corner) path. Use an explicit SetBy priority (not
			// SetWithCurrentPriority) so the override is accepted over the constructor default.
			IConsoleVariable* MarginAwareCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.SphereBoxMarginAware"));
			REQUIRE(MarginAwareCVar != nullptr);
			const bool bOriginalMarginAware = MarginAwareCVar->GetBool();
			MarginAwareCVar->Set(TEXT("0"));
			ON_SCOPE_EXIT{ MarginAwareCVar->Set(bOriginalMarginAware ? TEXT("1") : TEXT("0")); };

			const FContactPoint Contact = SphereBoxContactPoint(Sphere, FRigidTransform3::Identity, Box, FRigidTransform3::Identity);

			// Legacy path measures to the sharp outer vertex: Phi = dist(centre, outer vertex) - radius,
			// which is deeper than the rounded-corner value the margin-aware path would report.
			const FReal SharpVertexDistance = (SphereCentre - FVec3(HalfExtent)).Size();
			const FReal ExpectedLegacyPhi = SharpVertexDistance - SphereRadius;
			CAPTURE(Contact.Phi, ExpectedLegacyPhi);
			CHECK_THAT(Contact.Phi, Catch::Matchers::WithinAbs(ExpectedLegacyPhi, 0.5));
		}

		//
		// A margin box dropped onto a flat triangle mesh must rest with its bottom face on the floor.
		// The margin is face-neutral, so it must not shift the rest height up or down.
		//
		TEST_CASE("ChaosBoxMargin_BoxVsTrimesh_RestLocation", "[Chaos][Collision][Margin][unit]")
		{
			const float Dt = 1.0f / 60.0f;

			FChaosTestScene Scene;
			Scene.SetGravity(FVector3d(0, 0, -980));

			FSingleParticlePhysicsProxy* Floor = AddStaticTrimeshFloor(Scene);

			const FReal HalfExtent = 50.0;

			// Start the box in light contact (small initial penetration) rather than dropping it: a
			// broadphase pair then forms on frame 0, so the box cannot gain tunneling speed before the
			// contact engages. The solver pushes it up to the resting position.
			const FReal InitialPenetration = 0.5;
			FImplicitObjectPtr BoxGeom(new FImplicitBox3(FVec3(-HalfExtent), FVec3(HalfExtent), TestMargin));
			FSingleParticlePhysicsProxy* Box = Scene.AddDynamicProxy(TEXT("Box"), FTransform3d(FVector3d(0, 0, HalfExtent - InitialPenetration)), BoxGeom);
			Box->GetGameThreadAPI().SetV(FVector3d(0));

			for (int32 Tick = 0; Tick < 300; ++Tick)
			{
				Scene.TickSolver(Dt);
			}

			// Bottom face rests on the floor: centre Z == half-extent, independent of margin.
			const FReal RestZ = Box->GetGameThreadAPI().X().Z;
			const FReal RestVZ = Box->GetGameThreadAPI().V().Z;
			CAPTURE(RestZ, RestVZ);
			CHECK_THAT(RestZ, Catch::Matchers::WithinAbs(HalfExtent, 1.0));
			CHECK_THAT(RestVZ, Catch::Matchers::WithinAbs(0.0, 5.0));

			// Floor was registered directly (not owned by the harness); unregister before solver teardown.
			Scene.GetSolver()->UnregisterObject(Floor);
		}

		//
		// A margin box and margin convex pressed face-to-face must separate by the nominal-surface gap.
		// Margins are net-zero on flat faces, so they must neither inflate the separation nor cancel to a gap.
		//
		TEST_CASE("ChaosBoxMargin_BoxVsConvex_Separation", "[Chaos][Collision][Margin][unit]")
		{
			const float Dt = 1.0f / 60.0f;
			const FReal HalfExtent = 50.0;

			// 8 corners of a cube at +/-HalfExtent.
			TArray<FConvex::FVec3Type> ConvexVertices;
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				ConvexVertices.Emplace(
					(Corner & 1) ? (FRealSingle)HalfExtent : -(FRealSingle)HalfExtent,
					(Corner & 2) ? (FRealSingle)HalfExtent : -(FRealSingle)HalfExtent,
					(Corner & 4) ? (FRealSingle)HalfExtent : -(FRealSingle)HalfExtent);
			}

			SECTION("Detected face separation accounts for both margins")
			{
				FChaosTestScene Scene;
				Scene.SetGravity(FVector3d(0));

				const FReal Overlap = 5.0;

				// Kinematic margin box at the origin; its +X face sits at X == HalfExtent.
				FImplicitObjectPtr BoxGeom(new FImplicitBox3(FVec3(-HalfExtent), FVec3(HalfExtent), TestMargin));
				Scene.AddKinematicProxy(TEXT("Box"), FTransform3d(FVector3d(0)), BoxGeom);

				// Convex of the same outer size and margin, placed so its -X face overlaps the box +X face.
				FImplicitObjectPtr ConvexGeom(new FConvex(ConvexVertices, TestMargin));
				Scene.AddDynamicProxy(TEXT("Convex"), FTransform3d(FVector3d(2.0 * HalfExtent - Overlap, 0, 0)), ConvexGeom);

				Scene.TickSolver(Dt);

				// Margins are net-zero on flat faces, so the detected face-face separation equals the
				// nominal-surface overlap (-Overlap) -- not inflated by either margin, not cancelled to a gap.
				const FPBDCollisionConstraints& Constraints = Scene.GetSolver()->GetEvolution()->GetCollisionConstraints();
				REQUIRE(Constraints.NumConstraints() == 1);

				const FPBDCollisionConstraint& Collision = Constraints.GetConstConstraint(0);
				REQUIRE(Collision.NumManifoldPoints() >= 1);

				const float DeepestPhi = GetDeepestPhi(Collision);
				const FVec3 WorldNormal = Collision.CalculateWorldContactNormal();
				CAPTURE(DeepestPhi, WorldNormal.X, WorldNormal.Y, WorldNormal.Z);
				CHECK_THAT(DeepestPhi, Catch::Matchers::WithinAbs(-Overlap, 0.5));
				CHECK_THAT(FMath::Abs(WorldNormal.X), Catch::Matchers::WithinAbs(1.0, 0.02));
			}

			SECTION("Convex rests on box at the margin-correct separation")
			{
				FChaosTestScene Scene;
				Scene.SetGravity(FVector3d(0, 0, -980));

				// Kinematic margin box at the origin; its +Z face sits at Z == HalfExtent.
				FImplicitObjectPtr BoxGeom(new FImplicitBox3(FVec3(-HalfExtent), FVec3(HalfExtent), TestMargin));
				Scene.AddKinematicProxy(TEXT("Box"), FTransform3d(FVector3d(0)), BoxGeom);

				// Drop the convex onto the box's top face from just above.
				FImplicitObjectPtr ConvexGeom(new FConvex(ConvexVertices, TestMargin));
				FSingleParticlePhysicsProxy* Convex = Scene.AddDynamicProxy(TEXT("Convex"), FTransform3d(FVector3d(0, 0, 2.0 * HalfExtent + 1.0)), ConvexGeom);

				for (int32 Tick = 0; Tick < 300; ++Tick)
				{
					Scene.TickSolver(Dt);
				}

				// Faces touch with margins net-zero: convex centre rests at 2*HalfExtent.
				const FReal RestZ = Convex->GetGameThreadAPI().X().Z;
				const FReal RestVZ = Convex->GetGameThreadAPI().V().Z;
				CAPTURE(RestZ, RestVZ);
				CHECK_THAT(RestZ, Catch::Matchers::WithinAbs(2.0 * HalfExtent, 1.0));
				CHECK_THAT(RestVZ, Catch::Matchers::WithinAbs(0.0, 5.0));
			}
		}
	}
}