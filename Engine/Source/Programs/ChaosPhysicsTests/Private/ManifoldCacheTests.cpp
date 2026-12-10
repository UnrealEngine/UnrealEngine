// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/Box.h"
#include "Chaos/Collision/CollisionConstraintAllocator.h"
#include "Chaos/Collision/CollisionContext.h"
#include "Chaos/Collision/CollisionFilter.h"
#include "Chaos/Collision/CollisionVisitor.h"
#include "Chaos/Collision/ContactPoint.h"
#include "Chaos/Collision/PBDCollisionConstraint.h"
#include "Chaos/ContactModification.h"
#include "Chaos/Core.h"
#include "Chaos/HeightField.h"
#include "Chaos/ImplicitObjectScaled.h"
#include "Chaos/MidPhaseModification.h"
#include "Chaos/PBDCollisionConstraints.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/PBDRigidsSOAs.h"
#include "Chaos/ShapeInstance.h"
#include "Chaos/SimCallbackObject.h"
#include "Chaos/Sphere.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "ChaosTestHarness.h"
#include "ChaosTestScene.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopedCVar.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

namespace Chaos
{
	namespace Collisions
	{
		// Forward declare this function for testing.
		void ConstructSphereBoxOneShotManifold(
			const FSphere& Sphere,
			const FRigidTransform3& SphereTransform,
			const FImplicitBox3& Box,
			const FRigidTransform3& BoxTransform,
			const FReal Dt,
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
	namespace
	{
		constexpr FRealSingle Tolerance = UE_KINDA_SMALL_NUMBER;
		// The retention scale the tests create constraints with (the default of "p.Chaos.Collision.ManifoldCache.RetentionScale")
		constexpr FRealSingle RetentionScale = 0.02f;

		static_assert(Chaos_Collision_ManifoldCacheMaxPoints == 4, "The eviction and frozen normal scenarios below are written for a four point cache");

		// A bounded shape's size metric in the retention formula: half the diagonal of its local-space AABB.
		// The same rule applies to every shape type, so a sphere of radius r contributes sqrt(3) * r.
		FRealSingle HalfAabbDiagonal(const FVec3& AabbExtents)
		{
			return FRealSingle(0.5 * AabbExtents.Length());
		}

		// A sphere and a box particle with a collision constraint
		class FManifoldCacheTestScene
		{
		public:
			FManifoldCacheTestScene(const FReal SphereRadius, const FVec3& BoxHalfExtents)
				: Particles(UniqueIndices)
			{
				SphereImplicit = MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0), SphereRadius);
				BoxImplicit = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtents, BoxHalfExtents);
				ParticleHandles = Particles.CreateDynamicParticles(2);
				ParticleHandles[0]->SetGeometry(SphereImplicit);
				ParticleHandles[1]->SetGeometry(BoxImplicit);
			}

			FShapeInstance* GetSphereShape() { return ParticleHandles[0]->ShapeInstances()[0].Get(); }
			FShapeInstance* GetBoxShape() { return ParticleHandles[1]->ShapeInstances()[0].Get(); }

			const TSphere<FReal, 3>& GetSphereGeometry() const { return SphereImplicit->GetObjectChecked<TSphere<FReal, 3>>(); }
			const FImplicitBox3& GetBoxGeometry() const { return BoxImplicit->GetObjectChecked<TBox<FReal, 3>>(); }

			// Create the constraint and enable manifold caching (same as when "p.Chaos.Collision.ManifoldCache.Enabled" is set,
			// with InRetentionScale standing in for "p.Chaos.Collision.ManifoldCache.RetentionScale"). Tests that feed hand-built
			// candidates may label the pair with another ShapesType to select the cache rules of that pair type.
			void MakeConstraint(const FReal CullDistance, const bool bEnableManifoldCache = true, const FRealSingle InRetentionScale = RetentionScale, const EContactShapesType ShapesType = EContactShapesType::SphereBox)
			{
				const bool bUseManifold = true;
				Constraint = FPBDCollisionConstraint();
				FPBDCollisionConstraint::Make(
					ParticleHandles[0], SphereImplicit, GetSphereShape(), nullptr, FRigidTransform3::Identity,
					ParticleHandles[1], BoxImplicit, GetBoxShape(), nullptr, FRigidTransform3::Identity,
					CullDistance, bUseManifold, ShapesType, Constraint);

				if (bEnableManifoldCache)
				{
					Constraint.InitManifoldCache(InRetentionScale);
				}
			}

			// One tick with the narrow phase running on the pair
			void Step(const FRigidTransform3& SphereTransform, const FRigidTransform3& BoxTransform)
			{
				const FReal Dt = FReal(1.0 / 60.0);
				Constraint.SetShapeWorldTransforms(SphereTransform, BoxTransform);
				Constraint.ResetActiveManifoldContacts();
				Collisions::ConstructSphereBoxOneShotManifold(GetSphereGeometry(), SphereTransform, GetBoxGeometry(), BoxTransform, Dt, Constraint);
				Constraint.UpdateManifoldCache();
			}

			// One tick where the narrow phase is skipped for the pair (e.g. bounds culled): cache
			// maintenance still runs on the current transforms
			void StepWithoutNarrowPhase(const FRigidTransform3& SphereTransform, const FRigidTransform3& BoxTransform)
			{
				Constraint.SetShapeWorldTransforms(SphereTransform, BoxTransform);
				Constraint.UpdateManifoldCache();
			}

			// One tick where hand-built candidates stand in for the narrow phase output
			void StepWithCandidates(const FRigidTransform3& SphereTransform, const FRigidTransform3& BoxTransform, const TArrayView<const FContactPoint>& Candidates)
			{
				Constraint.SetShapeWorldTransforms(SphereTransform, BoxTransform);
				Constraint.SetOneShotManifoldContacts(Candidates);
				Constraint.UpdateManifoldCache();
			}

			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles;
			TArray<FPBDRigidParticleHandle*> ParticleHandles;
			FImplicitObjectPtr SphereImplicit;
			FImplicitObjectPtr BoxImplicit;
			FPBDCollisionConstraint Constraint;
		};

		FContactPoint MakeCandidate(const FVec3& ShapeContactPoint0, const FVec3& ShapeContactPoint1, const FVec3& ShapeContactNormal, const FReal Phi)
		{
			FContactPoint ContactPoint;
			ContactPoint.ShapeContactPoints[0] = ShapeContactPoint0;
			ContactPoint.ShapeContactPoints[1] = ShapeContactPoint1;
			ContactPoint.ShapeContactNormal = ShapeContactNormal;
			ContactPoint.Phi = Phi;
			ContactPoint.FaceIndex = INDEX_NONE;
			ContactPoint.ContactType = EContactPointType::VertexPlane;
			return ContactPoint;
		}

		FVec3 GetWorldNormal(const FPBDCollisionConstraint& Constraint, const int32 PointIndex)
		{
			// This is how the solver and the contact modification callbacks derive the world normal
			return Constraint.GetShapeWorldTransform1().TransformVectorNoScale(FVec3(Constraint.GetManifoldPoints()[PointIndex].ContactPoint.ShapeContactNormal));
		}

		FRealSingle ComputeRetentionThreshold(const FImplicitObjectPtr& SphereImplicit, const FImplicitObjectPtr& BoxImplicit, const FRealSingle SphereOverride = 0, const FRealSingle BoxOverride = 0)
		{
			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles(UniqueIndices);
			TArray<FPBDRigidParticleHandle*> ParticleHandles = Particles.CreateDynamicParticles(2);
			ParticleHandles[0]->SetGeometry(SphereImplicit);
			ParticleHandles[1]->SetGeometry(BoxImplicit);
			ParticleHandles[0]->ShapeInstances()[0]->SetManifoldCacheRetentionOverride(SphereOverride);
			ParticleHandles[1]->ShapeInstances()[0]->SetManifoldCacheRetentionOverride(BoxOverride);

			FPBDCollisionConstraint Constraint;
			FPBDCollisionConstraint::Make(
				ParticleHandles[0], SphereImplicit, ParticleHandles[0]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				ParticleHandles[1], BoxImplicit, ParticleHandles[1]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				7.0, true, EContactShapesType::SphereBox, Constraint);
			Constraint.InitManifoldCache(RetentionScale);

			return Constraint.GetUseManifoldCache() ? Constraint.GetManifoldCacheRetentionThreshold() : 0.0f;
		}

		// A flat slab of triangles for sphere vs. triangle mesh tests. The top surface at Z = 0 is a QuadsPerSide x QuadsPerSide
		// grid over [-HalfSpan, HalfSpan]^2 and the bottom is two triangles at Z = -Thickness (a zero-thickness bound would
		// make the broadphase miss bodies above it). Top quad (QuadX, QuadY) is split along its diagonal into triangle
		// 2 * (QuadY * QuadsPerSide + QuadX) (the half where X - X0 >= Y - Y0) and the next index. The mesh is wrapped
		// in a scaled implicit, as the engine does for static mesh collision. VertexOffset moves every vertex in mesh space.
		FImplicitObjectPtr MakeTrimeshSlab(const FReal HalfSpan, const FReal Thickness, const int32 QuadsPerSide, const FVec3& Scale, const FVec3& VertexOffset = FVec3(0))
		{
			const FReal QuadSize = 2.0 * HalfSpan / FReal(QuadsPerSide);
			TArray<FVec3f> Positions;
			Positions.Reserve((QuadsPerSide + 1) * (QuadsPerSide + 1) + 4);
			for (int32 VertexY = 0; VertexY <= QuadsPerSide; ++VertexY)
			{
				for (int32 VertexX = 0; VertexX <= QuadsPerSide; ++VertexX)
				{
					Positions.Emplace(FRealSingle(-HalfSpan + FReal(VertexX) * QuadSize), FRealSingle(-HalfSpan + FReal(VertexY) * QuadSize), 0.0f);
				}
			}
			const int32 BottomVertex0 = Positions.Num();
			Positions.Emplace(FRealSingle(-HalfSpan), FRealSingle(-HalfSpan), FRealSingle(-Thickness));
			Positions.Emplace(FRealSingle(HalfSpan), FRealSingle(-HalfSpan), FRealSingle(-Thickness));
			Positions.Emplace(FRealSingle(HalfSpan), FRealSingle(HalfSpan), FRealSingle(-Thickness));
			Positions.Emplace(FRealSingle(-HalfSpan), FRealSingle(HalfSpan), FRealSingle(-Thickness));

			TArray<TVec3<int32>> Indices;
			Indices.Reserve(2 * QuadsPerSide * QuadsPerSide + 2);
			for (int32 QuadY = 0; QuadY < QuadsPerSide; ++QuadY)
			{
				for (int32 QuadX = 0; QuadX < QuadsPerSide; ++QuadX)
				{
					const int32 Vertex00 = QuadY * (QuadsPerSide + 1) + QuadX;
					const int32 Vertex10 = Vertex00 + 1;
					const int32 Vertex01 = Vertex00 + QuadsPerSide + 1;
					const int32 Vertex11 = Vertex01 + 1;
					Indices.Emplace(Vertex00, Vertex10, Vertex11);	// +Z normal
					Indices.Emplace(Vertex00, Vertex11, Vertex01);	// +Z normal
				}
			}
			Indices.Emplace(BottomVertex0, BottomVertex0 + 2, BottomVertex0 + 1);	// -Z normal
			Indices.Emplace(BottomVertex0, BottomVertex0 + 3, BottomVertex0 + 2);

			for (FVec3f& Position : Positions)
			{
				Position += FVec3f(VertexOffset);
			}

			TArray<uint16> Materials;
			Materials.Init(0, Indices.Num());

			FTriangleMeshImplicitObject::ParticlesType Particles(MoveTemp(Positions));
			TRefCountPtr<FTriangleMeshImplicitObject> TriangleMesh(new FTriangleMeshImplicitObject(MoveTemp(Particles), MoveTemp(Indices), MoveTemp(Materials)));
			return MakeImplicitObjectPtr<TImplicitObjectScaled<FTriangleMeshImplicitObject>>(TriangleMesh, Scale);
		}

		// The index of the top triangle of a unit-scale MakeTrimeshSlab mesh under a point given in mesh space
		int32 ExpectedTopTriangleIndex(const FReal HalfSpan, const int32 QuadsPerSide, const FVec3& MeshPoint)
		{
			const FReal QuadSize = 2.0 * HalfSpan / FReal(QuadsPerSide);
			const int32 QuadX = FMath::Clamp(FMath::FloorToInt32((MeshPoint.X + HalfSpan) / QuadSize), 0, QuadsPerSide - 1);
			const int32 QuadY = FMath::Clamp(FMath::FloorToInt32((MeshPoint.Y + HalfSpan) / QuadSize), 0, QuadsPerSide - 1);
			const FReal LocalX = MeshPoint.X + HalfSpan - FReal(QuadX) * QuadSize;
			const FReal LocalY = MeshPoint.Y + HalfSpan - FReal(QuadY) * QuadSize;
			return 2 * (QuadY * QuadsPerSide + QuadX) + ((LocalX >= LocalY) ? 0 : 1);
		}

		// A dynamic sphere and a static triangle mesh slab with a sphere vs. triangle mesh collision constraint. Step()
		// runs the real sphere vs. mesh narrow phase, so the candidates are the pruned output of the mesh contact generator.
		class FManifoldCacheTriMeshTestScene
		{
		public:
			static constexpr FReal HalfSpan = 200.0;
			static constexpr FReal Thickness = 100.0;
			static constexpr int32 QuadsPerSide = 2;

			explicit FManifoldCacheTriMeshTestScene(const FReal SphereRadius)
				: Particles(UniqueIndices)
			{
				SphereImplicit = MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0), SphereRadius);
				MeshImplicit = MakeTrimeshSlab(HalfSpan, Thickness, QuadsPerSide, FVec3(1));
				SphereHandle = Particles.CreateDynamicParticles(1)[0];
				MeshHandle = Particles.CreateStaticParticles(1)[0];
				SphereHandle->SetGeometry(SphereImplicit);
				MeshHandle->SetGeometry(MeshImplicit);
			}

			FShapeInstance* GetSphereShape() { return SphereHandle->ShapeInstances()[0].Get(); }
			FShapeInstance* GetMeshShape() { return MeshHandle->ShapeInstances()[0].Get(); }

			// The expected triangle index under a world point when the mesh transform is the identity
			int32 ExpectedTriangleIndex(const FVec3& WorldPoint) const { return ExpectedTopTriangleIndex(HalfSpan, QuadsPerSide, WorldPoint); }

			// Create the constraint and try to enable manifold caching; bAllowSphereMesh sets
			// "p.Chaos.Collision.ManifoldCache.SphereMesh" for the call
			void MakeConstraint(const FReal CullDistance, const bool bAllowSphereMesh, const FRealSingle InRetentionScale = RetentionScale)
			{
				FScopedCVar<bool> SphereMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.SphereMesh"), bAllowSphereMesh);
				const bool bUseManifold = true;
				Constraint = FPBDCollisionConstraint();
				FPBDCollisionConstraint::Make(
					SphereHandle, SphereImplicit, GetSphereShape(), nullptr, FRigidTransform3::Identity,
					MeshHandle, MeshImplicit, GetMeshShape(), nullptr, FRigidTransform3::Identity,
					CullDistance, bUseManifold, EContactShapesType::SphereTriMesh, Constraint);
				Constraint.InitManifoldCache(InRetentionScale);
			}

			// One tick with the sphere vs. triangle mesh narrow phase running on the pair
			void Step(const FRigidTransform3& SphereTransform, const FRigidTransform3& MeshTransform)
			{
				const FReal Dt = FReal(1.0 / 60.0);
				Constraint.SetShapeWorldTransforms(SphereTransform, MeshTransform);
				Constraint.ResetActiveManifoldContacts();
				Collisions::ConstructQuadraticConvexTriMeshOneShotManifold(*SphereImplicit, SphereTransform, *MeshImplicit, MeshTransform, Dt, Constraint);
				Constraint.UpdateManifoldCache();
			}

			// One tick where the narrow phase is skipped for the pair: cache maintenance still runs on the current transforms
			void StepWithoutNarrowPhase(const FRigidTransform3& SphereTransform, const FRigidTransform3& MeshTransform)
			{
				Constraint.SetShapeWorldTransforms(SphereTransform, MeshTransform);
				Constraint.UpdateManifoldCache();
			}

			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles;
			FPBDRigidParticleHandle* SphereHandle = nullptr;
			FGeometryParticleHandle* MeshHandle = nullptr;
			FImplicitObjectPtr SphereImplicit;
			FImplicitObjectPtr MeshImplicit;
			FPBDCollisionConstraint Constraint;
		};

		// Registers a static triangle mesh floor (top surface at Z = 0) with the scene's solver. The harness Add* helpers
		// compute mass properties, which a triangle mesh does not support, so the floor is built as a static particle.
		// Its filter matches the harness bodies and the trace type admits the mesh to simple collision.
		FSingleParticlePhysicsProxy* AddStaticTrimeshFloor(LowLevelTest::FChaosTestScene& Scene)
		{
			FSingleParticlePhysicsProxy* Floor = FSingleParticlePhysicsProxy::Create(FGeometryParticle::CreateParticle());
			FRigidBodyHandle_External& FloorGT = Floor->GetGameThreadAPI();
			FloorGT.SetGeometry(MakeTrimeshSlab(5000.0, 200.0, 1, FVec3(1)));
			FloorGT.SetX(FVec3(0));

			const EFilterFlags FilterFlags = EFilterFlags::SimpleCollision | EFilterFlags::ContactNotify | EFilterFlags::ModifyContacts;
			const Filter::FShapeFilterData ShapeFilter = Filter::FShapeFilterBuilder::BuildBlockAll(FilterFlags);
			for (int32 ShapeIndex = 0; ShapeIndex < FloorGT.ShapesArray().Num(); ++ShapeIndex)
			{
				FloorGT.SetShapeSimCollisionEnabled(ShapeIndex, true);
				FloorGT.SetShapeQueryCollisionEnabled(ShapeIndex, true);
				FloorGT.SetShapeFilterData(ShapeIndex, ShapeFilter);
				FloorGT.SetShapeCollisionTraceType(ShapeIndex, EChaosCollisionTraceFlag::Chaos_CTF_UseComplexAsSimple);
			}

			Scene.GetSolver()->RegisterObject(Floor);
			return Floor;
		}

		// Disables every midphase on the ticks where bDisableMidPhases is set, so collision detection skips a pair
		// without either body moving
		class FManifoldCacheMidPhaseDisableCallback final : public TSimCallbackObject<FSimCallbackNoInput, FSimCallbackNoOutput, ESimCallbackOptions::MidPhaseModification>
		{
		public:
			bool bDisableMidPhases = false;

		private:
			virtual void OnMidPhaseModification_Internal(FMidPhaseModifierAccessor& Modifier) override
			{
				if (bDisableMidPhases)
				{
					Modifier.VisitMidPhases([](FMidPhaseModifier& MidPhase)
					{
						MidPhase.Disable();
					});
				}
			}
		};

		// Two box particles with a box/box collision constraint. Box 1 is the lower box, box 0 the one that moves.
		class FBoxBoxManifoldCacheTestScene
		{
		public:
			explicit FBoxBoxManifoldCacheTestScene(const FVec3& BoxHalfExtents)
				: Particles(UniqueIndices)
			{
				BoxImplicit0 = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtents, BoxHalfExtents);
				BoxImplicit1 = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtents, BoxHalfExtents);
				ParticleHandles = Particles.CreateDynamicParticles(2);
				ParticleHandles[0]->SetGeometry(BoxImplicit0);
				ParticleHandles[1]->SetGeometry(BoxImplicit1);
			}

			// Create the constraint with both shapes on the same retention override and enable manifold caching.
			// Whether a box/box constraint takes the cache depends on "p.Chaos.Collision.ManifoldCache.BoxBox".
			void MakeConstraint(const FReal CullDistance, const FRealSingle RetentionOverride)
			{
				ParticleHandles[0]->ShapeInstances()[0]->SetManifoldCacheRetentionOverride(RetentionOverride);
				ParticleHandles[1]->ShapeInstances()[0]->SetManifoldCacheRetentionOverride(RetentionOverride);

				const bool bUseManifold = true;
				Constraint = FPBDCollisionConstraint();
				FPBDCollisionConstraint::Make(
					ParticleHandles[0], BoxImplicit0, ParticleHandles[0]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
					ParticleHandles[1], BoxImplicit1, ParticleHandles[1]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
					CullDistance, bUseManifold, EContactShapesType::BoxBox, Constraint);
				Constraint.InitManifoldCache(RetentionScale);
			}

			// One tick where hand-built candidates stand in for the narrow phase output
			void StepWithCandidates(const FRigidTransform3& Box0Transform, const FRigidTransform3& Box1Transform, const TArrayView<const FContactPoint>& Candidates)
			{
				Constraint.SetShapeWorldTransforms(Box0Transform, Box1Transform);
				Constraint.SetOneShotManifoldContacts(Candidates);
				Constraint.UpdateManifoldCache();
			}

			// One tick where the narrow phase is skipped for the pair: cache maintenance still runs on the current transforms
			void StepWithoutNarrowPhase(const FRigidTransform3& Box0Transform, const FRigidTransform3& Box1Transform)
			{
				Constraint.SetShapeWorldTransforms(Box0Transform, Box1Transform);
				Constraint.UpdateManifoldCache();
			}

			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles;
			TArray<FPBDRigidParticleHandle*> ParticleHandles;
			FImplicitObjectPtr BoxImplicit0;
			FImplicitObjectPtr BoxImplicit1;
			FPBDCollisionConstraint Constraint;
		};

		// The scene's single constraint, whether or not it was active on the last tick
		const FPBDCollisionConstraint* FindConstraintIncludingExpired(FPBDCollisionConstraints& Collisions)
		{
			const FPBDCollisionConstraint* Found = nullptr;
			Collisions.GetConstraintAllocator().VisitConstCollisions([&Found](const FPBDCollisionConstraint& Constraint)
			{
				Found = &Constraint;
				return ECollisionVisitorResult::Stop;
			}, ECollisionVisitorFlags::VisitAllCurrentAndExpired);
			return Found;
		}
	}

	// The cache is opt-in. This pins the shipping default of the cvar so that a change of default has to be
	// deliberate. The disabled behaviour itself is covered by the one shot manifold test below.
	TEST_CASE("ManifoldCache - Disabled by default", "[Chaos][Collision][ManifoldCache][unit]")
	{
		IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"));
		REQUIRE(EnabledCVar != nullptr);
		CHECK_FALSE(EnabledCVar->GetBool());

		IConsoleVariable* SphereMeshCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.SphereMesh"));
		REQUIRE(SphereMeshCVar != nullptr);
		CHECK_FALSE(SphereMeshCVar->GetBool());

		IConsoleVariable* ConvexMeshCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"));
		REQUIRE(ConvexMeshCVar != nullptr);
		CHECK_FALSE(ConvexMeshCVar->GetBool());
	}

	// Box (and convex) vs. triangle mesh pairs are admitted to the cache only with ConvexMesh; the sphere-only
	// SphereMesh flag does not admit them.
	TEST_CASE("ManifoldCache - Box vs triangle mesh pairs are admitted only with ConvexMesh", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		FImplicitObjectPtr BoxImplicit = MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(-50), FVec3(50));
		FImplicitObjectPtr MeshImplicit = MakeTrimeshSlab(200.0, 100.0, 2, FVec3(1));
		FPBDRigidParticleHandle* BoxHandle = Particles.CreateDynamicParticles(1)[0];
		FGeometryParticleHandle* MeshHandle = Particles.CreateStaticParticles(1)[0];
		BoxHandle->SetGeometry(BoxImplicit);
		MeshHandle->SetGeometry(MeshImplicit);

		const auto MakeBoxMeshConstraint = [&](const bool bAllowSphereMesh)
		{
			FScopedCVar<bool> SphereMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.SphereMesh"), bAllowSphereMesh);
			FPBDCollisionConstraint Constraint;
			FPBDCollisionConstraint::Make(
				BoxHandle, BoxImplicit, BoxHandle->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				MeshHandle, MeshImplicit, MeshHandle->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				FReal(5), true, EContactShapesType::BoxTriMesh, Constraint);
			Constraint.InitManifoldCache(RetentionScale);
			return Constraint.GetUseManifoldCache();
		};

		SECTION("Not admitted by default, nor by the sphere-mesh flag")
		{
			CHECK_FALSE(MakeBoxMeshConstraint(false));
			CHECK_FALSE(MakeBoxMeshConstraint(true));
		}

		SECTION("Admitted with ConvexMesh")
		{
			FScopedCVar<bool> Scope(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"), true);
			CHECK(MakeBoxMeshConstraint(false));
		}
	}

	// A constraint without manifold caching behaves as a one shot manifold: a step with no detected
	// contact produces an empty manifold
	TEST_CASE("ManifoldCache - Constraint without a cache is a one shot manifold", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.MakeConstraint(1.0, /*bEnableManifoldCache*/ false);
		CHECK_FALSE(Scene.Constraint.GetUseManifoldCache());

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());		// Phi = -1
		const FRigidTransform3 SphereSeparated(FVec3(0, 0, 153), FRotation3::FromIdentity());	// Phi = 3 > CullDistance

		Scene.Step(SphereTouching, BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 1);

		Scene.Step(SphereSeparated, BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 0);
	}

	// The CVars reach new constraints through the solver: every tick copies them into the collision detector
	// settings, and the mid-phase initializes the cache on constraint creation when the enable setting is on,
	// using the retention scale setting for shapes without an override
	TEST_CASE("ManifoldCache - CVars configure the cache on new constraints", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;

		const bool bEnabled = GENERATE(false, true);
		CAPTURE(bEnabled);
		const FRealSingle ScaleFromCVar = 0.05f;
		FScopedCVar<bool> EnabledScope(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"), bEnabled);
		FScopedCVar<float> RetentionScaleScope(TEXT("p.Chaos.Collision.ManifoldCache.RetentionScale"), ScaleFromCVar);

		// A 50 cm sphere sunk 1 cm into the top face of a kinematic box. The sphere is the smaller shape, so its
		// contribution is the pair's retention threshold
		const FReal SphereRadius = 50.0;
		FChaosTestScene Scene;
		Scene.AddKinematicBox(TEXT("Floor"), FTransform3d(FVector3d(0, 0, -50)), FVector3d(500, 500, 50));
		Scene.AddDynamicSphere(TEXT("Sphere"), FTransform3d(FVector3d(0, 0, 49)), SphereRadius);
		Scene.TickSolver(1.0f / 60.0f);

		const FPBDCollisionConstraints& Collisions = Scene.GetSolver()->GetEvolution()->GetCollisionConstraints();
		REQUIRE(Collisions.NumConstraints() == 1);
		const FPBDCollisionConstraint& Constraint = Collisions.GetConstConstraint(0);
		CHECK(Constraint.GetUseManifoldCache() == bEnabled);
		if (bEnabled)
		{
			CHECK_THAT(Constraint.GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(ScaleFromCVar * HalfAabbDiagonal(FVec3(2.0 * SphereRadius)), Tolerance));
		}
	}

	// Both CVars apply to a constraint when it is created. Changing either one at runtime destroys the existing
	// collisions on the next tick (see OnCollisionConfigCVarChanged in PBDRigidsSolver.cpp), so the pair is rebuilt
	// in the new mode instead of keeping a cache the setting no longer asks for
	TEST_CASE("ManifoldCache - Changing a CVar rebuilds existing constraints", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;

		FScopedCVar<bool> EnabledScope(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"), true);

		// A 50 cm sphere sunk 1 cm into the top face of a kinematic box. The sphere is put back in place with zero
		// velocity before every tick so the pair stays in contact with the same geometry on every tick.
		const float Dt = 1.0f / 60.0f;
		const FReal SphereRadius = 50.0;
		const FVec3 SpherePosition(0, 0, 49);
		FChaosTestScene Scene;
		Scene.SetGravity(FVector3d(0));
		Scene.AddKinematicBox(TEXT("Floor"), FTransform3d(FVector3d(0, 0, -50)), FVector3d(500, 500, 50));
		FSingleParticlePhysicsProxy* SphereProxy = Scene.AddDynamicSphere(TEXT("Sphere"), FTransform3d(SpherePosition), SphereRadius);
		const FPBDCollisionConstraints& Collisions = Scene.GetSolver()->GetEvolution()->GetCollisionConstraints();

		const auto ResetSphere = [SphereProxy, &SpherePosition]()
		{
			SphereProxy->GetGameThreadAPI().SetX(SpherePosition);
			SphereProxy->GetGameThreadAPI().SetR(FRotation3::FromIdentity());
			SphereProxy->GetGameThreadAPI().SetV(FVec3(0));
			SphereProxy->GetGameThreadAPI().SetW(FVec3(0));
		};

		// Tick 1: a cached constraint with one point
		ResetSphere();
		Scene.TickSolver(Dt);
		REQUIRE(Collisions.NumConstraints() == 1);
		CHECK(Collisions.GetConstConstraint(0).GetUseManifoldCache());
		CHECK(Collisions.GetConstConstraint(0).NumManifoldPoints() == 1);
		CHECK(Collisions.GetConstConstraint(0).IsInitialContact());

		// Tick 2: the cache is turned off before the tick. The cached constraint is destroyed and the pair gets a
		// plain constraint, which starts over as an initial contact. The inner scope carries its own tag: releasing
		// a temp value removes every entry with the same tag, and the outer scope's value must survive.
		{
			FScopedCVar<bool> DisabledScope(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"), false, FName(TEXT("ManifoldCacheTestDisable")));
			ResetSphere();
			Scene.TickSolver(Dt);
			REQUIRE(Collisions.NumConstraints() == 1);
			CHECK_FALSE(Collisions.GetConstConstraint(0).GetUseManifoldCache());
			CHECK(Collisions.GetConstConstraint(0).IsInitialContact());
		}

		// Tick 3: releasing the inner scope restored the enabled value, which counts as a change too. The pair is
		// rebuilt with a cache
		ResetSphere();
		Scene.TickSolver(Dt);
		REQUIRE(Collisions.NumConstraints() == 1);
		CHECK(Collisions.GetConstConstraint(0).GetUseManifoldCache());
		CHECK(Collisions.GetConstConstraint(0).IsInitialContact());

		// Tick 4: no change. The constraint persists and the contact is no longer initial
		ResetSphere();
		Scene.TickSolver(Dt);
		REQUIRE(Collisions.NumConstraints() == 1);
		CHECK(Collisions.GetConstConstraint(0).GetUseManifoldCache());
		CHECK_FALSE(Collisions.GetConstConstraint(0).IsInitialContact());

		// Tick 5: a retention scale change rebuilds the pair as well, and the new threshold comes from the new scale
		{
			const FRealSingle NewScale = 0.05f;
			FScopedCVar<float> RetentionScaleScope(TEXT("p.Chaos.Collision.ManifoldCache.RetentionScale"), NewScale);
			ResetSphere();
			Scene.TickSolver(Dt);
			REQUIRE(Collisions.NumConstraints() == 1);
			CHECK(Collisions.GetConstConstraint(0).IsInitialContact());
			CHECK_THAT(Collisions.GetConstConstraint(0).GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(NewScale * HalfAabbDiagonal(FVec3(2.0 * SphereRadius)), Tolerance));
		}
	}

	// A cached manifold persists only across consecutive ticks on which the constraint was active. When collision
	// detection skips the pair for a tick, the cached point and the saved contact data are cleared, so the next
	// contact starts as an initial contact and cannot inherit a friction anchor from before the gap.
	TEST_CASE("ManifoldCache - Cached points do not survive an inactive tick", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;

		FScopedCVar<bool> EnabledScope(TEXT("p.Chaos.Collision.ManifoldCache.Enabled"), true);

		// A 50 cm sphere sunk 1 cm into the top face of a kinematic box. The sphere is put back in place with zero
		// velocity before every tick so the contact geometry is the same on every tick that runs collision detection.
		const float Dt = 1.0f / 60.0f;
		const FVec3 SpherePosition(0, 0, 49);
		FChaosTestScene Scene;
		Scene.SetGravity(FVector3d(0));
		Scene.AddKinematicBox(TEXT("Floor"), FTransform3d(FVector3d(0, 0, -50)), FVector3d(500, 500, 50));
		FSingleParticlePhysicsProxy* SphereProxy = Scene.AddDynamicSphere(TEXT("Sphere"), FTransform3d(SpherePosition), 50.0);
		FManifoldCacheMidPhaseDisableCallback* MidPhaseCallback = Scene.GetSolver()->CreateAndRegisterSimCallbackObject_External<FManifoldCacheMidPhaseDisableCallback>();
		FPBDCollisionConstraints& Collisions = Scene.GetSolver()->GetEvolution()->GetCollisionConstraints();

		const auto ResetSphere = [SphereProxy, &SpherePosition]()
		{
			SphereProxy->GetGameThreadAPI().SetX(SpherePosition);
			SphereProxy->GetGameThreadAPI().SetR(FRotation3::FromIdentity());
			SphereProxy->GetGameThreadAPI().SetV(FVec3(0));
			SphereProxy->GetGameThreadAPI().SetW(FVec3(0));
		};

		// Tick 1: contact. The constraint is active with one cached point, and the contact is new.
		ResetSphere();
		Scene.TickSolver(Dt);
		REQUIRE(Collisions.NumConstraints() == 1);
		const FPBDCollisionConstraint* Constraint = FindConstraintIncludingExpired(Collisions);
		REQUIRE(Constraint != nullptr);
		REQUIRE(Constraint->GetUseManifoldCache());
		REQUIRE(Constraint->NumManifoldPoints() == 1);
		CHECK(Constraint->IsInitialContact());
		CHECK(Constraint->GetManifoldPoint(0).Flags.bInitialContact);
		CHECK_FALSE(Constraint->GetManifoldPoint(0).Flags.bHasStaticFrictionAnchor);

		// Tick 2: collision detection skips the pair. The constraint is inactive but stays in memory with its cached point.
		ResetSphere();
		MidPhaseCallback->bDisableMidPhases = true;
		Scene.TickSolver(Dt);
		MidPhaseCallback->bDisableMidPhases = false;
		CHECK(Collisions.NumConstraints() == 0);
		REQUIRE(FindConstraintIncludingExpired(Collisions) == Constraint);
		CHECK(Constraint->NumManifoldPoints() == 1);

		// Tick 3: contact again with the tick 1 geometry. The manifold is rebuilt from scratch: the contact is initial
		// and the saved contact data from tick 1 is gone, so the new point cannot carry a friction anchor from before the gap.
		ResetSphere();
		Scene.TickSolver(Dt);
		REQUIRE(Collisions.NumConstraints() == 1);
		REQUIRE(FindConstraintIncludingExpired(Collisions) == Constraint);
		REQUIRE(Constraint->NumManifoldPoints() == 1);
		CHECK(Constraint->IsInitialContact());
		CHECK(Constraint->GetManifoldPoint(0).Flags.bInitialContact);
		CHECK_FALSE(Constraint->GetManifoldPoint(0).Flags.bHasStaticFrictionAnchor);
	}

	// A cached point survives a tick on which the narrow phase reports no candidates, as long as it
	// stays within the retention envelope.
	TEST_CASE("ManifoldCache - Retains a point across a zero candidate step", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		CHECK(Scene.Constraint.GetUseManifoldCache());
		CHECK(Scene.Constraint.GetManifoldCacheRetentionThreshold() == 5.0f);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;

		// Touching: the narrow phase produces one candidate (Phi = -1)
		Scene.Step(FRigidTransform3(FVec3(0, 0, 149), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-1.0, Tolerance));

		// Separated by 3: beyond the cull distance (no candidate) but within the retention
		// threshold, so the cached point survives with an updated separation
		Scene.Step(FRigidTransform3(FVec3(0, 0, 153), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(3.0, Tolerance));
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(3.0, Tolerance));
	}

	// A cached point is dropped when the separation along its stored normal exceeds the threshold
	TEST_CASE("ManifoldCache - Drops a point beyond the normal separation", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;

		Scene.Step(FRigidTransform3(FVec3(0, 0, 149), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		// Separation 4.9 < threshold (5): retained
		Scene.Step(FRigidTransform3(FVec3(0, 0, 154.9), FRotation3::FromIdentity()), BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 1);

		// Separation 5.0 = threshold: retained. A point is dropped only when it exceeds the threshold
		Scene.Step(FRigidTransform3(FVec3(0, 0, 155.0), FRotation3::FromIdentity()), BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 1);

		// Separation 5.1 > threshold: dropped
		Scene.Step(FRigidTransform3(FVec3(0, 0, 155.1), FRotation3::FromIdentity()), BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 0);

		// With no manifold point left the constraint reports the sentinel separation, which is what
		// the mid-phase compares against the cull distance to deactivate the pair
		CHECK(Scene.Constraint.GetPhi() == TNumericLimits<FReal>::Max());
	}

	// A cached point is dropped when it drifts laterally (perpendicular to its stored normal)
	// beyond the threshold. The sphere slides at constant height, so the separation stays at -1
	// and only the lateral offset changes.
	TEST_CASE("ManifoldCache - Drops a point on lateral drift", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;

		Scene.Step(FRigidTransform3(FVec3(0, 0, 149), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		SECTION("Pure lateral drift")
		{
			// Lateral offset 4.9 < threshold (5): retained with the separation unchanged
			Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(4.9, 0, 149), FRotation3::FromIdentity()), BoxTransform);
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
			CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-1.0, Tolerance));

			// Lateral offset 5.1 > threshold: dropped
			Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(5.1, 0, 149), FRotation3::FromIdentity()), BoxTransform);
			CHECK(Scene.Constraint.NumManifoldPoints() == 0);
		}

		SECTION("Normal and lateral offsets are tested separately")
		{
			// Separation 4 and lateral offset 4 are each within the threshold although the offset
			// vector between the anchors is 5.66 long: retained
			Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(4, 0, 154), FRotation3::FromIdentity()), BoxTransform);
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
			CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(4.0, Tolerance));
		}
	}

	// The stored normal is frozen in world space when the point is written: it does not rotate with
	// either body, and stays fixed until the cached point is overwritten or dropped
	TEST_CASE("ManifoldCache - Frozen normal does not rotate with the bodies", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		Scene.Step(FRigidTransform3(FVec3(0, 0, 149), FRotation3::FromIdentity()), FRigidTransform3::Identity);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(GetWorldNormal(Scene.Constraint, 0).Z, Catch::Matchers::WithinAbs(1.0, Tolerance));

		// Rotate both bodies a little. If the normal rotated with the box, the observed world normal
		// would gain a Y component of ~sin(2deg) = 0.035. The angles are bounded by the lateral
		// envelope: the box rotation moves the box-side anchor by 100 * sin(angle) and the sphere
		// rotation moves the sphere-side anchor by 50 * sin(angle), and the combined lateral offset
		// must stay below the threshold (5) for the point to survive
		const FReal Angle = FMath::DegreesToRadians(2.0);
		const FRigidTransform3 RotatedSphereTransform(FVec3(0, 0, 149), FRotation3::FromAxisAngle(FVec3(0, 1, 0), Angle));
		const FRigidTransform3 RotatedBoxTransform(FVec3(0), FRotation3::FromAxisAngle(FVec3(1, 0, 0), Angle));
		Scene.StepWithoutNarrowPhase(RotatedSphereTransform, RotatedBoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		const FVec3 WorldNormal = GetWorldNormal(Scene.Constraint, 0);
		CHECK_THAT(WorldNormal.X, Catch::Matchers::WithinAbs(0.0, Tolerance));
		CHECK_THAT(WorldNormal.Y, Catch::Matchers::WithinAbs(0.0, Tolerance));
		CHECK_THAT(WorldNormal.Z, Catch::Matchers::WithinAbs(1.0, Tolerance));
	}

	// Per-point disable and solve-enable flags (set by contact modification) are per-tick transient
	// state: a disabled cached point stays in the cache and is envelope-managed, but the
	// next tick's maintenance re-enables it so the modifier can re-decide on its flags.
	TEST_CASE("ManifoldCache - Maintenance re-enables retained points", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());	// Phi = -1

		Scene.Step(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		// A modification callback disables the point after this tick's maintenance
		Scene.Constraint.DisableManifoldPoint(0);
		Scene.Constraint.SetManifoldPointPositionSolveEnabled(0, false);
		Scene.Constraint.SetManifoldPointVelocitySolveEnabled(0, false);
		Scene.Constraint.SetManifoldPointFrictionEnabled(0, false);
		CHECK(Scene.Constraint.GetManifoldPoints()[0].Flags.bDisabled);

		// Next tick, with the narrow phase not producing any new contacts the point is retained and
		// re-enabled
		Scene.StepWithoutNarrowPhase(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_FALSE(Scene.Constraint.GetManifoldPoints()[0].Flags.bDisabled);
		CHECK_FALSE(Scene.Constraint.GetManifoldPoints()[0].Flags.bDisablePositionSolve);
		CHECK_FALSE(Scene.Constraint.GetManifoldPoints()[0].Flags.bDisableVelocitySolve);
		CHECK_FALSE(Scene.Constraint.GetManifoldPoints()[0].Flags.bDisableFriction);
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-1.0, Tolerance));

		// A disabled point is still envelope-managed: it is dropped when the surfaces separate
		// beyond the retention threshold, exactly like an enabled point
		Scene.Constraint.DisableManifoldPoint(0);
		Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 156), FRotation3::FromIdentity()), BoxTransform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 0);
	}

	// A point added by a modification callback bypasses the merge path and carries no frozen normal. It belongs to
	// the step it was added on: maintenance removes it and keeps only the detected points.
	TEST_CASE("ManifoldCache - Points added by a modification callback are not retained", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());	// Phi = -1

		Scene.Step(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		const FVec3f DetectedShapePoint0 = Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0];

		// A modification callback adds a point after this tick's maintenance, outside the match radius of the
		// detected point
		FPBDCollisionConstraint* ConstraintPtr = &Scene.Constraint;
		FCollisionContactModifier Modifier(MakeArrayView(&ConstraintPtr, 1), FReal(1.0 / 60.0));
		FContactPairModifier PairModifier(&Scene.Constraint, Modifier);
		const FVec3 WorldNormal(0, 0, 1);
		const FVec3 WorldPos1(20, 0, 100);
		const FVec3 WorldPos0 = WorldPos1 - 0.5 * WorldNormal;
		const int32 AddedIndex = PairModifier.AddContact(WorldPos0, WorldPos1, WorldNormal);
		REQUIRE(AddedIndex == 1);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[1].ContactPoint.Phi, Catch::Matchers::WithinAbs(-0.5, Tolerance));

		// Next tick without new candidates: the detected point is retained and the added point is gone
		Scene.StepWithoutNarrowPhase(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(DetectedShapePoint0, float(Tolerance)));
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-1.0, Tolerance));

		// The same holds on a tick with the narrow phase running: the added point does not enter the merge
		PairModifier.AddContact(WorldPos0, WorldPos1, WorldNormal);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
		Scene.Step(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(DetectedShapePoint0, float(Tolerance)));
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-1.0, Tolerance));
	}

	// A retained point re-enters AssignSavedManifoldPoints like a freshly detected point: maintenance drops the
	// friction anchor and initial depth carried over from the previous solve, so they can only come back from saved
	// contact data that still matches.
	TEST_CASE("ManifoldCache - Maintenance resets a retained point's friction anchor", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());	// Phi = -1

		Scene.Step(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		// The previous solve left a friction anchor away from the contact point and an initial depth on the point
		{
			FManifoldPoint& SolvedPoint = Scene.Constraint.GetManifoldPoints()[0];
			const FVec3f AnchorOffset(2.0f, 0.0f, 0.0f);
			SolvedPoint.ShapeAnchorPoints[0] = SolvedPoint.ContactPoint.ShapeContactPoints[0] + AnchorOffset;
			SolvedPoint.ShapeAnchorPoints[1] = SolvedPoint.ContactPoint.ShapeContactPoints[1] + AnchorOffset;
			SolvedPoint.InitialPhi = -0.5f;
			SolvedPoint.Flags.bHasStaticFrictionAnchor = true;
		}

		// Next tick, with no new candidate, the point is retained without that history
		Scene.StepWithoutNarrowPhase(SphereTouching, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		const FManifoldPoint& RetainedPoint = Scene.Constraint.GetManifoldPoints()[0];
		CHECK_FALSE(RetainedPoint.Flags.bHasStaticFrictionAnchor);
		CHECK_THAT((RetainedPoint.ShapeAnchorPoints[0] - RetainedPoint.ContactPoint.ShapeContactPoints[0]).Size(), Catch::Matchers::WithinAbs(0.0, Tolerance));
		CHECK_THAT((RetainedPoint.ShapeAnchorPoints[1] - RetainedPoint.ContactPoint.ShapeContactPoints[1]).Size(), Catch::Matchers::WithinAbs(0.0, Tolerance));
		CHECK_THAT(RetainedPoint.InitialPhi, Catch::Matchers::WithinAbs(0.0, Tolerance));
	}

	// The material follows the manifold in cached mode as it does in one shot mode: a merged candidate on a new face
	// changes the constraint's material face index and marks the material for a fresh lookup
	TEST_CASE("ManifoldCache - Merged contacts update the material face index", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);
		REQUIRE(Scene.Constraint.GetUseManifoldCache());

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());
		const FVec3 Normal(0, 0, 1);
		const FVec3 SphereAnchor(0, 0, -50);
		const FVec3 BoxAnchor(0, 0, 100);

		FContactPoint FaceThree = MakeCandidate(SphereAnchor, BoxAnchor, Normal, -1.0);
		FaceThree.FaceIndex = 3;
		Scene.StepWithCandidates(SphereTouching, BoxTransform, MakeArrayView(&FaceThree, 1));
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		// GetCollisionMaterial is deprecated in favour of per-property getters, none of which exposes the face index
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		CHECK(Scene.Constraint.GetCollisionMaterial().FaceIndex == 3);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// The same anchor on another face replaces the cached point and moves the material with it
		FContactPoint FaceFive = MakeCandidate(SphereAnchor, BoxAnchor, Normal, -1.0);
		FaceFive.FaceIndex = 5;
		Scene.StepWithCandidates(SphereTouching, BoxTransform, MakeArrayView(&FaceFive, 1));
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		CHECK(Scene.Constraint.GetCollisionMaterial().FaceIndex == 5);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	// The face index check runs after maintenance: when the first cached point is dropped, the material follows the
	// point that is first in the manifold afterwards
	TEST_CASE("ManifoldCache - Material face index follows the first point after a drop", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);
		REQUIRE(Scene.Constraint.GetUseManifoldCache());

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;
		const FRigidTransform3 SphereTouching(FVec3(0, 0, 149), FRotation3::FromIdentity());

		// Two points beyond each other's match radius. Their normals point opposite ways so that lifting the sphere
		// separates the first point beyond the threshold while the second reads as deeper penetration. The candidate
		// depth only decides admission (it must be inside the cull distance); maintenance recomputes it from the anchors.
		FContactPoint FaceThree = MakeCandidate(FVec3(0, 0, -50), FVec3(0, 0, 100), FVec3(0, 0, 1), -1.0);
		FaceThree.FaceIndex = 3;
		FContactPoint FaceFive = MakeCandidate(FVec3(10, 0, -50), FVec3(10, 0, 100), FVec3(0, 0, -1), -1.0);
		FaceFive.FaceIndex = 5;
		const FContactPoint Candidates[] = { FaceThree, FaceFive };
		Scene.StepWithCandidates(SphereTouching, BoxTransform, MakeArrayView(Candidates));
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		CHECK(Scene.Constraint.GetCollisionMaterial().FaceIndex == 3);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// Lift by 6.5: the first point's separation becomes 5.5 (dropped), the second's -5.5 (retained)
		Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 155.5), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.FaceIndex == 5);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		CHECK(Scene.Constraint.GetCollisionMaterial().FaceIndex == 5);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	// A candidate within the match radius of a cached point overwrites that point's geometry (it does not add a duplicate)
	TEST_CASE("ManifoldCache - Match update preserves the point", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(1.0);

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;

		Scene.Step(FRigidTransform3(FVec3(0, 0, 149), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-1.0, Tolerance));

		// New detection at a slightly different depth: matches the cached point and overwrites its geometry
		Scene.Step(FRigidTransform3(FVec3(0, 0, 148.5), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-1.5, Tolerance));

		Scene.Step(FRigidTransform3(FVec3(0, 0, 149.5), FRotation3::FromIdentity()), BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-0.5, Tolerance));

		// New detection with the sphere rotated about X. The narrow phase reports the sphere-side
		// anchor in the sphere's frame, so the anchor moves by 2 * 50 * sin(2deg) = 3.5 < threshold (5):
		// the candidate still matches the cached point and overwrites its anchor
		const FRigidTransform3 RotatedSphereTransform(FVec3(0, 0, 149), FRotation3::FromAxisAngle(FVec3(1, 0, 0), FMath::DegreesToRadians(4.0)));
		Scene.Step(RotatedSphereTransform, BoxTransform);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		const FVec3f ExpectedAnchor = FVec3f(RotatedSphereTransform.InverseTransformPositionNoScale(FVec3(0, 0, 99)));
		CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(ExpectedAnchor, Tolerance));
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(-1.0, Tolerance));
	}

	// A candidate is matched against the cached anchors on the first shape within the retention threshold.
	// Within that radius it overwrites the nearest cached point. Beyond it, it is added as a new point.
	TEST_CASE("ManifoldCache - Match radius decides between replacing and adding a point", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(20.0);	// Large cull distance so the candidates below are not pre-culled

		// Each candidate reads a separation of Phi with no lateral offset at the identity transforms,
		// so maintenance retains every point and the point count reflects the merge alone
		const FVec3 Normal(0, 0, 1);
		const FReal Phi = -1.0;
		auto MakeConsistentCandidate = [Normal, Phi](const FVec3& SphereAnchor)
		{
			return MakeCandidate(SphereAnchor, SphereAnchor - Phi * Normal, Normal, Phi);
		};

		const FVec3 CachedAnchor(0, 0, -50);
		{
			const FContactPoint Candidates[] = { MakeConsistentCandidate(CachedAnchor) };
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(Candidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		}

		SECTION("A candidate within the match radius replaces the cached point")
		{
			// Anchor distance 4.9 < threshold (5)
			const FVec3 NearAnchor = CachedAnchor + FVec3(4.9, 0, 0);
			const FContactPoint Candidates[] = { MakeConsistentCandidate(NearAnchor) };
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(Candidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
			CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(FVec3f(NearAnchor), Tolerance));
		}

		SECTION("A candidate beyond the match radius is added as a second point")
		{
			// Anchor distance 5.1 > threshold (5)
			const FVec3 FarAnchor = CachedAnchor + FVec3(5.1, 0, 0);
			const FContactPoint Candidates[] = { MakeConsistentCandidate(FarAnchor) };
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(Candidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
			CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(FVec3f(CachedAnchor), Tolerance));
			CHECK(Scene.Constraint.GetManifoldPoints()[1].ContactPoint.ShapeContactPoints[0].Equals(FVec3f(FarAnchor), Tolerance));
		}
	}

	// A sphere/box candidate is matched by its sphere-side anchor by default and by its box-side anchor with
	// SphereBoxMatchInBoxSpace. The moved candidate's sphere anchor is 5.1 from the cached one (beyond the threshold of 5)
	// while its box anchor is 1 away, as when a spinning sphere keeps touching the same spot on the box.
	TEST_CASE("ManifoldCache - Sphere/box match space", "[Chaos][Collision][ManifoldCache][unit]")
	{
		IConsoleVariable* MatchInBoxSpaceCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.SphereBoxMatchInBoxSpace"));
		REQUIRE(MatchInBoxSpaceCVar != nullptr);
		CHECK_FALSE(MatchInBoxSpaceCVar->GetBool());

		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);

		// Both candidates read a separation of Phi along the normal and a lateral offset below the threshold
		// at the identity transforms, so maintenance retains every point and the point count reflects the merge alone
		const FVec3 Normal(0, 0, 1);
		const FReal Phi = -1.0;
		const FVec3 CachedSphereAnchor(0, 0, -50);
		const FVec3 CachedBoxAnchor = CachedSphereAnchor - Phi * Normal;
		const FVec3 MovedSphereAnchor = CachedSphereAnchor + FVec3(5.1, 0, 0);
		const FVec3 MovedBoxAnchor = CachedBoxAnchor + FVec3(1.0, 0, 0);
		const FContactPoint CachedCandidates[] = { MakeCandidate(CachedSphereAnchor, CachedBoxAnchor, Normal, Phi) };
		const FContactPoint MovedCandidates[] = { MakeCandidate(MovedSphereAnchor, MovedBoxAnchor, Normal, Phi) };

		SECTION("By default the moved candidate is added as a second point")
		{
			FScopedCVar<bool> MatchInBoxSpaceScope(TEXT("p.Chaos.Collision.ManifoldCache.SphereBoxMatchInBoxSpace"), false);
			Scene.MakeConstraint(20.0);
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(CachedCandidates));
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(MovedCandidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
			CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[1].Equals(FVec3f(CachedBoxAnchor), Tolerance));
			CHECK(Scene.Constraint.GetManifoldPoints()[1].ContactPoint.ShapeContactPoints[1].Equals(FVec3f(MovedBoxAnchor), Tolerance));
		}

		SECTION("With SphereBoxMatchInBoxSpace the moved candidate replaces the cached point")
		{
			FScopedCVar<bool> MatchInBoxSpaceScope(TEXT("p.Chaos.Collision.ManifoldCache.SphereBoxMatchInBoxSpace"), true);
			Scene.MakeConstraint(20.0);
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(CachedCandidates));
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(MovedCandidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
			CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].Equals(FVec3f(MovedSphereAnchor), Tolerance));
			CHECK(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[1].Equals(FVec3f(MovedBoxAnchor), Tolerance));
		}

		SECTION("SphereBoxMatchInBoxSpace does not change the match space of other pair types")
		{
			FScopedCVar<bool> MatchInBoxSpaceScope(TEXT("p.Chaos.Collision.ManifoldCache.SphereBoxMatchInBoxSpace"), true);
			Scene.MakeConstraint(20.0, true, RetentionScale, EContactShapesType::SphereConvex);
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(CachedCandidates));
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(MovedCandidates));
			CHECK(Scene.Constraint.NumManifoldPoints() == 2);
		}
	}

	// Candidates with separation greater than the retention threshold are not admitted to the cache
	TEST_CASE("ManifoldCache - Admission rejects candidates beyond the threshold", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(5.0f);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(6.0f);
		Scene.MakeConstraint(20.0);	// Large cull distance so the candidates below are not pre-culled

		const FRigidTransform3 BoxTransform = FRigidTransform3::Identity;

		// Candidate at separation 5.1 > threshold (5): rejected
		{
			const FContactPoint Candidates[] = { MakeCandidate(FVec3(0, 0, -50), FVec3(0, 0, 100), FVec3(0, 0, 1), 5.1) };
			Scene.StepWithCandidates(FRigidTransform3(FVec3(0, 0, 155.1), FRotation3::FromIdentity()), BoxTransform, MakeArrayView(Candidates));
			CHECK(Scene.Constraint.NumManifoldPoints() == 0);
		}

		// Candidate at separation 4.9 < threshold: admitted
		{
			const FContactPoint Candidates[] = { MakeCandidate(FVec3(0, 0, -50), FVec3(0, 0, 100), FVec3(0, 0, 1), 4.9) };
			Scene.StepWithCandidates(FRigidTransform3(FVec3(0, 0, 154.9), FRotation3::FromIdentity()), BoxTransform, MakeArrayView(Candidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
			CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.Phi, Catch::Matchers::WithinAbs(4.9, Tolerance));
		}
	}

	// When one more candidate than the cache holds arrives, the deepest of all points is always
	// retained and the retained set prefers larger planar coverage.
	TEST_CASE("ManifoldCache - Eviction retains the deepest point and is deterministic", "[Chaos][Collision][ManifoldCache][unit]")
	{
		// Small threshold so the spread-out candidates below never match-update each other
		const FRealSingle Threshold = 1.0f;

		const FVec3 BoxAnchor = FVec3(0, 0, 100);
		const FVec3 Normal = FVec3(0, 0, 1);

		// Four cached points: A is the deepest and is also the point whose eviction would maximize
		// the retained area. It must survive still. D is a shallow interior point.
		const FContactPoint CandidateA = MakeCandidate(FVec3(2, 2, -50), BoxAnchor, Normal, -5.0);	// deepest, interior
		const FContactPoint CandidateB = MakeCandidate(FVec3(10, 0, -50), BoxAnchor, Normal, -1.0);
		const FContactPoint CandidateC = MakeCandidate(FVec3(0, 10, -50), BoxAnchor, Normal, -1.0);
		const FContactPoint CandidateD = MakeCandidate(FVec3(0, 0, -50), BoxAnchor, Normal, -1.0);
		// One more candidate than the cache holds, far from all cached anchors, so it must evict one of them
		const FContactPoint CandidateE = MakeCandidate(FVec3(10, 10, -50), BoxAnchor, Normal, -1.0);
		const FContactPoint Candidates[] = { CandidateA, CandidateB, CandidateC, CandidateD, CandidateE };

		auto RunMergeSequence = [Candidates](FPBDCollisionConstraint& Constraint)
		{
			Constraint.SetShapeWorldTransforms(FRigidTransform3::Identity, FRigidTransform3::Identity);
			Constraint.ResetActiveManifoldContacts();
			Constraint.SetOneShotManifoldContacts(MakeArrayView(Candidates));
		};

		auto GetAnchors = [](const FPBDCollisionConstraint& Constraint) -> TArray<FVec3f>
		{
			TArray<FVec3f> Anchors;
			for (const FManifoldPoint& Point : Constraint.GetManifoldPoints())
			{
				Anchors.Add(Point.ContactPoint.ShapeContactPoints[0]);
			}
			return Anchors;
		};

		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(Threshold);
		Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(Threshold);
		Scene.MakeConstraint(20.0);
		RunMergeSequence(Scene.Constraint);

		CHECK(Scene.Constraint.NumManifoldPoints() == Chaos_Collision_ManifoldCacheMaxPoints);
		const TArray<FVec3f> Anchors = GetAnchors(Scene.Constraint);

		// The deepest point (A) must be retained
		CHECK(Anchors.Contains(FVec3f(CandidateA.ShapeContactPoints[0])));
		// The candidate always ends up in the cache when the merge reaches eviction
		CHECK(Anchors.Contains(FVec3f(CandidateE.ShapeContactPoints[0])));
		// The interior point (D) is the unique area-maximizing eviction
		CHECK_FALSE(Anchors.Contains(FVec3f(CandidateD.ShapeContactPoints[0])));
		CHECK(Anchors.Contains(FVec3f(CandidateB.ShapeContactPoints[0])));
		CHECK(Anchors.Contains(FVec3f(CandidateC.ShapeContactPoints[0])));

		// Determinism check: an identical merge sequence on a fresh constraint produces the identical
		// point set, slot for slot
		FManifoldCacheTestScene Scene2(50.0, FVec3(100, 100, 100));
		Scene2.GetSphereShape()->SetManifoldCacheRetentionOverride(Threshold);
		Scene2.GetBoxShape()->SetManifoldCacheRetentionOverride(Threshold);
		Scene2.MakeConstraint(20.0);
		RunMergeSequence(Scene2.Constraint);

		const TArray<FVec3f> Anchors2 = GetAnchors(Scene2.Constraint);
		REQUIRE(Anchors.Num() == Anchors2.Num());
		for (int32 AnchorIndex = 0; AnchorIndex < Anchors.Num(); ++AnchorIndex)
		{
			CHECK(Anchors[AnchorIndex] == Anchors2[AnchorIndex]);
		}
	}

	// Dropping a cached point must not disturb the frozen normals of the points that survive it.
	// The normals live in a side array kept index-parallel to the manifold points, and a drop shifts
	// every later entry down by one - so if the two arrays ever fell out of step, survivor i would
	// silently report survivor i+1's normal. Four points with distinct, non-parallel normals make that
	// mix-up observable at every slot.
	//
	// The drop is driven by geometry. A point is dropped when its separation along its own frozen
	// normal exceeds the threshold. Each point is admitted at a different starting separation, so a
	// single sphere translation along +Z carries them across the threshold in a fixed order - which
	// lets one step drop exactly the intended leading points while the rest survive with a wide margin.
	TEST_CASE("ManifoldCache - Dropping a point keeps the survivors' frozen normals", "[Chaos][Collision][ManifoldCache][unit]")
	{
		// Small threshold so the spread-out anchors never match-update each other, and so a modest
		// translation is enough to push a point out of the envelope
		const FRealSingle Threshold = 1.0f;

		// Slot 0 is +Z; slots 1..3 tilt toward +X, +Y and -X. All share n.z = 0.8, so a +Z translation
		// of dz raises every tilted point's separation by 0.8 dz and slot 0's by dz, and adds a lateral
		// drift of only 0.6 dz to the tilted points - well inside the threshold for the steps used here.
		const FVec3 Normals[4] =
		{
			FVec3(0, 0, 1),
			FVec3(0.6, 0, 0.8),
			FVec3(0, 0.6, 0.8),
			FVec3(-0.6, 0, 0.8),
		};
		const FVec3 Anchors[4] =
		{
			FVec3(-10, -10, -50),
			FVec3( 10, -10, -50),
			FVec3( 10,  10, -50),
			FVec3(-10,  10, -50),
		};

		// Starting separations, descending by slot. At the identity transforms the separation is
		// dot(p0 - p1, n), so placing p1 = p0 - s0 n gives slot i a starting separation of s0[i].
		// Slot 0 sits closest to the threshold and is always the first to go.
		const FReal StartingSeparations[4] = { 0.9, 0.5, 0.0, -0.5 };

		// Admit all four at the identity transforms. Each point's normal is frozen in world space at that
		// moment, so the world normal it must keep reporting is the one it was admitted with.
		auto AdmitFour = [Threshold, &Anchors, &Normals, &StartingSeparations](FManifoldCacheTestScene& Scene)
		{
			Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(Threshold);
			Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(Threshold);
			Scene.MakeConstraint(20.0);

			FContactPoint Candidates[4];
			for (int32 SlotIndex = 0; SlotIndex < 4; ++SlotIndex)
			{
				const FVec3 Anchor1 = Anchors[SlotIndex] - StartingSeparations[SlotIndex] * Normals[SlotIndex];
				Candidates[SlotIndex] = MakeCandidate(Anchors[SlotIndex], Anchor1, Normals[SlotIndex], StartingSeparations[SlotIndex]);
			}
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, MakeArrayView(Candidates));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 4);
		};

		// Look up which slot a surviving point came from by its anchor, then check it still reports that slot's normal
		auto CheckSurvivorsKeepTheirNormals = [&Anchors, &Normals](const FPBDCollisionConstraint& Constraint, const TArray<int32>& ExpectedSurvivingSlots)
		{
			REQUIRE(Constraint.NumManifoldPoints() == ExpectedSurvivingSlots.Num());
			for (int32 PointIndex = 0; PointIndex < Constraint.NumManifoldPoints(); ++PointIndex)
			{
				const FVec3f Anchor = Constraint.GetManifoldPoints()[PointIndex].ContactPoint.ShapeContactPoints[0];
				int32 AdmittedSlot = INDEX_NONE;
				for (int32 SlotIndex = 0; SlotIndex < 4; ++SlotIndex)
				{
					if (Anchor.Equals(FVec3f(Anchors[SlotIndex]), Tolerance))
					{
						AdmittedSlot = SlotIndex;
					}
				}
				REQUIRE(AdmittedSlot != INDEX_NONE);
				CHECK(ExpectedSurvivingSlots.Contains(AdmittedSlot));

				const FVec3 WorldNormal = GetWorldNormal(Constraint, PointIndex);
				CHECK(WorldNormal.Equals(Normals[AdmittedSlot], Tolerance));
			}
		};

		// Step the sphere to a translation with no narrow phase, so only cache maintenance runs
		auto Translate = [](FManifoldCacheTestScene& Scene, const FVec3& SphereTranslation)
		{
			Scene.StepWithoutNarrowPhase(FRigidTransform3(SphereTranslation, FRotation3::FromIdentity()), FRigidTransform3::Identity);
		};

		// Separations after a +Z translation of dz: slot 0 = 0.9 + dz; slots 1..3 = s0 + 0.8 dz.
		// A drop compacts the array, so every check below also proves the survivors shifted down intact.

		SECTION("Drop the first point")
		{
			// dz = 0.5: slot 0 -> 1.4 (dropped); slot 1 -> 0.9, slot 2 -> 0.4, slot 3 -> -0.1 (retained)
			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			AdmitFour(Scene);
			Translate(Scene, FVec3(0, 0, 0.5));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 1, 2, 3 });
		}

		SECTION("Drop the first two points in one step")
		{
			// dz = 1.0: slot 0 -> 1.9, slot 1 -> 1.3 (both dropped); slot 2 -> 0.8, slot 3 -> 0.3 (retained).
			// Two removals in one maintenance pass exercise the shift-down twice in a row.
			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			AdmitFour(Scene);
			Translate(Scene, FVec3(0, 0, 1.0));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 2, 3 });
		}

		SECTION("Drop all but the last point")
		{
			// dz = 1.3: slots 0..2 -> 2.2, 1.54, 1.04 (dropped); slot 3 -> 0.54 (retained).
			// The lone survivor must be the original last slot, carried down to index 0 with its own normal.
			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			AdmitFour(Scene);
			Translate(Scene, FVec3(0, 0, 1.3));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 3 });
		}

		SECTION("Drop points across successive steps")
		{
			// Drop one point per step. Each later drop happens on an array that has already been
			// compacted, so the side array must have been compacted in step with it every time.
			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			AdmitFour(Scene);
			Translate(Scene, FVec3(0, 0, 0.5));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 1, 2, 3 });
			Translate(Scene, FVec3(0, 0, 1.0));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 2, 3 });
			Translate(Scene, FVec3(0, 0, 1.3));
			CheckSurvivorsKeepTheirNormals(Scene.Constraint, { 3 });
		}
	}

	// The retention threshold is the pair-min over the two shapes' contributions: an explicit
	// per-shape override when set, otherwise RetentionScale x shape size metric
	TEST_CASE("ManifoldCache - Retention threshold overrides and formula", "[Chaos][Collision][ManifoldCache][unit]")
	{
		const FReal SphereRadius = 50.0;
		const FVec3 BoxHalfExtents = FVec3(100, 100, 100);

		// Both shapes overridden: the pair threshold is the smaller override.
		// Representative pair thresholds for a small sphere against a large box.
		SECTION("Both shapes overridden")
		{
			const FRealSingle BallOverride = 6.09599888f;
			const FRealSingle ChassisOverride = 6.506811984f;

			FManifoldCacheTestScene Scene(SphereRadius, BoxHalfExtents);
			Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(BallOverride);
			Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(ChassisOverride);
			Scene.MakeConstraint(7.0);

			CHECK(Scene.Constraint.GetUseManifoldCache());
			CHECK(Scene.Constraint.GetManifoldCacheRetentionThreshold() == BallOverride);
		}

		// One override against a large shape: the override wins (minimum threshold chosen)
		SECTION("One override against a large shape")
		{
			const FRealSingle BallOverride = 6.09599888f;

			FManifoldCacheTestScene Scene(SphereRadius, FVec3(10000, 10000, 100));
			Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(BallOverride);
			Scene.MakeConstraint(7.0);

			CHECK(Scene.Constraint.GetUseManifoldCache());
			CHECK(Scene.Constraint.GetManifoldCacheRetentionThreshold() == BallOverride);
		}

		// No overrides: the formula applies to both shapes.
		// Every bounded shape's size metric is half its local-space AABB diagonal.
		SECTION("No overrides")
		{
			FManifoldCacheTestScene Scene(SphereRadius, BoxHalfExtents);
			Scene.MakeConstraint(7.0);

			const FRealSingle ExpectedSphereContribution = RetentionScale * HalfAabbDiagonal(FVec3(2.0 * SphereRadius));
			const FRealSingle ExpectedBoxContribution = RetentionScale * HalfAabbDiagonal(2.0 * BoxHalfExtents);
			const FRealSingle ExpectedThreshold = FMath::Min(ExpectedSphereContribution, ExpectedBoxContribution);

			CHECK(Scene.Constraint.GetUseManifoldCache());
			CHECK_THAT(Scene.Constraint.GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(ExpectedThreshold, Tolerance));
		}

		// The formula scale is the retention scale passed when the constraint is created (the midphase passes
		// "p.Chaos.Collision.ManifoldCache.RetentionScale", see the CVar test above)
		SECTION("Formula scale is the creation-time retention scale")
		{
			const FRealSingle OverriddenRetentionScale = 0.05f;

			FManifoldCacheTestScene Scene(SphereRadius, BoxHalfExtents);
			Scene.MakeConstraint(7.0, /*bEnableManifoldCache*/ true, OverriddenRetentionScale);

			CHECK_THAT(Scene.Constraint.GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(OverriddenRetentionScale * HalfAabbDiagonal(FVec3(2.0 * SphereRadius)), Tolerance));
		}

		// Unsupported pair types do not enable manifold caching (sphere pairs, plus sphere vs. mesh pairs when allowed). Box/box pairs are opt-in through
		// "p.Chaos.Collision.ManifoldCache.BoxBox" (see the box/box tests below) and stay out by default
		SECTION("Unsupported pair type")
		{
			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles(UniqueIndices);
			TArray<FPBDRigidParticleHandle*> ParticleHandles = Particles.CreateDynamicParticles(2);
			FImplicitObjectPtr BoxImplicit0 = MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(-100), FVec3(100));
			FImplicitObjectPtr BoxImplicit1 = MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(-100), FVec3(100));
			ParticleHandles[0]->SetGeometry(BoxImplicit0);
			ParticleHandles[1]->SetGeometry(BoxImplicit1);

			const bool bUseManifold = true;
			FPBDCollisionConstraint Constraint;
			FPBDCollisionConstraint::Make(
				ParticleHandles[0], BoxImplicit0, ParticleHandles[0]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				ParticleHandles[1], BoxImplicit1, ParticleHandles[1]->ShapeInstances()[0].Get(), nullptr, FRigidTransform3::Identity,
				7.0, bUseManifold, EContactShapesType::BoxBox, Constraint);
			Constraint.InitManifoldCache(RetentionScale);

			CHECK_FALSE(Constraint.GetUseManifoldCache());
		}
	}

	// The retention formula is invariant to the shape's center
	TEST_CASE("ManifoldCache - Retention formula is pivot invariant", "[Chaos][Collision][ManifoldCache][unit]")
	{
		const FReal SphereRadius = 50.0;
		const FVec3 BoxHalfExtents = FVec3(100, 100, 100);

		// A large override on the partner shape so the pair-min reads the formula shape's contribution
		const FRealSingle LargePartnerOverride = 100.0f;

		// Sphere: authored centered vs authored at (30, -20, 10). Both must contribute exactly
		// RetentionScale x half the AABB diagonal
		SECTION("Sphere")
		{
			FImplicitObjectPtr CenteredSphere = MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0), SphereRadius);
			FImplicitObjectPtr OffCenterSphere = MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(30, -20, 10), SphereRadius);
			FImplicitObjectPtr Box = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtents, BoxHalfExtents);

			const FRealSingle CenteredThreshold = ComputeRetentionThreshold(CenteredSphere, Box, 0, LargePartnerOverride);
			const FRealSingle OffCenterThreshold = ComputeRetentionThreshold(OffCenterSphere, Box, 0, LargePartnerOverride);

			CHECK_THAT(CenteredThreshold, Catch::Matchers::WithinAbs(RetentionScale * HalfAabbDiagonal(FVec3(2.0 * SphereRadius)), Tolerance));
			CHECK(CenteredThreshold == OffCenterThreshold);
		}

		// Box: authored centered on the origin vs authored with its min corner at the origin (same
		// extents). Both must contribute exactly RetentionScale x half the AABB diagonal
		SECTION("Box")
		{
			FImplicitObjectPtr Sphere = MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0), SphereRadius);
			FImplicitObjectPtr CenteredBox = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtents, BoxHalfExtents);
			FImplicitObjectPtr TranslatedBox = MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(0), 2.0 * BoxHalfExtents);

			const FRealSingle CenteredThreshold = ComputeRetentionThreshold(Sphere, CenteredBox, LargePartnerOverride, 0);
			const FRealSingle TranslatedThreshold = ComputeRetentionThreshold(Sphere, TranslatedBox, LargePartnerOverride, 0);

			CHECK_THAT(CenteredThreshold, Catch::Matchers::WithinAbs(RetentionScale * HalfAabbDiagonal(2.0 * BoxHalfExtents), Tolerance));
			CHECK(CenteredThreshold == TranslatedThreshold);
		}
	}

	// Scaled and instanced sphere wrappers contribute half the diagonal of their effective (scaled) AABB
	TEST_CASE("ManifoldCache - Retention formula uses a wrapped sphere's effective bounds", "[Chaos][Collision][ManifoldCache][unit]")
	{
		const FReal EffectiveRadius = 50.0;
		const FRealSingle LargePartnerOverride = 100.0f;
		FImplicitObjectPtr Box = MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(-100), FVec3(100));

		// Scaled sphere: inner radius 25 authored off-center, uniform scale 2 -> effective radius 50, AABB extents 100
		SECTION("Scaled sphere")
		{
			FSpherePtr InnerSphere(new TSphere<FReal, 3>(FVec3(10, 0, 0), 25.0));
			FImplicitObjectPtr ScaledSphere = MakeImplicitObjectPtr<TImplicitObjectScaled<TSphere<FReal, 3>>>(InnerSphere, FVec3(2));

			const FRealSingle Threshold = ComputeRetentionThreshold(ScaledSphere, Box, 0, LargePartnerOverride);
			CHECK_THAT(Threshold, Catch::Matchers::WithinAbs(RetentionScale * HalfAabbDiagonal(FVec3(2.0 * EffectiveRadius)), Tolerance));
		}

		// Instanced sphere: radius 50 authored off-center -> effective radius 50, AABB extents 100
		SECTION("Instanced sphere")
		{
			FSpherePtr InnerSphere(new TSphere<FReal, 3>(FVec3(5, 5, 5), 50.0));
			FImplicitObjectPtr InstancedSphere = MakeImplicitObjectPtr<TImplicitObjectInstanced<TSphere<FReal, 3>>>(InnerSphere);

			const FRealSingle Threshold = ComputeRetentionThreshold(InstancedSphere, Box, 0, LargePartnerOverride);
			CHECK_THAT(Threshold, Catch::Matchers::WithinAbs(RetentionScale * HalfAabbDiagonal(FVec3(2.0 * EffectiveRadius)), Tolerance));
		}
	}

	// Box/box pairs join the cache only when "p.Chaos.Collision.ManifoldCache.BoxBox" is set. The pair threshold
	// follows the same override rule as any other pair.
	TEST_CASE("ManifoldCache - Box/box pairs are cached only with the BoxBox cvar", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;

		const bool bBoxBoxEnabled = GENERATE(false, true);
		CAPTURE(bBoxBoxEnabled);
		FScopedCVar<bool> BoxBoxScope(TEXT("p.Chaos.Collision.ManifoldCache.BoxBox"), bBoxBoxEnabled);

		const FRealSingle RetentionOverride = 6.5f;
		FBoxBoxManifoldCacheTestScene Scene(FVec3(100, 100, 100));
		Scene.MakeConstraint(7.0, RetentionOverride);

		CHECK(Scene.Constraint.GetUseManifoldCache() == bBoxBoxEnabled);
		if (bBoxBoxEnabled)
		{
			CHECK_THAT(Scene.Constraint.GetManifoldCacheRetentionThreshold(), Catch::Matchers::WithinAbs(RetentionOverride, Tolerance));
		}
	}

	// A box/box candidate is admitted only while it penetrates. A separated candidate inside the threshold neither
	// creates a point nor overwrites a cached one. The candidates are hand-built, so their Phi is what is tested; the
	// transforms keep the two boxes overlapping throughout.
	TEST_CASE("ManifoldCache - Box/box admits penetrating candidates only", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;
		FScopedCVar<bool> BoxBoxScope(TEXT("p.Chaos.Collision.ManifoldCache.BoxBox"), true);

		FBoxBoxManifoldCacheTestScene Scene(FVec3(100, 100, 100));
		Scene.MakeConstraint(7.0, 5.0f);

		// Box 1 with its top face on z = 0, box 0 sunk 1 cm into it
		const FRigidTransform3 Box1Transform(FVec3(0, 0, -100), FRotation3::FromIdentity());
		const FRigidTransform3 Box0Transform(FVec3(0, 0, 99), FRotation3::FromIdentity());
		const FVec3 Normal = FVec3(0, 0, 1);

		// Separated by 1 cm: inside the threshold, not admitted
		const FContactPoint Separated[] = { MakeCandidate(FVec3(0, 0, -100), FVec3(0, 0, 100), Normal, 1.0) };
		Scene.StepWithCandidates(Box0Transform, Box1Transform, Separated);
		CHECK(Scene.Constraint.NumManifoldPoints() == 0);

		// Penetrating by 1 cm: created
		const FContactPoint Penetrating[] = { MakeCandidate(FVec3(0, 0, -100), FVec3(0, 0, 100), Normal, -1.0) };
		Scene.StepWithCandidates(Box0Transform, Box1Transform, Penetrating);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		// A separated candidate 2 cm away, inside the match radius, leaves the cached point where it is
		const FContactPoint SeparatedNearby[] = { MakeCandidate(FVec3(2, 0, -100), FVec3(2, 0, 100), Normal, 1.0) };
		Scene.StepWithCandidates(Box0Transform, Box1Transform, SeparatedNearby);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(0.0f, Tolerance));

		// A penetrating candidate at the same place overwrites it
		const FContactPoint PenetratingNearby[] = { MakeCandidate(FVec3(2, 0, -100), FVec3(2, 0, 100), Normal, -1.0) };
		Scene.StepWithCandidates(Box0Transform, Box1Transform, PenetratingNearby);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(2.0f, Tolerance));
	}

	// A box/box pair gives up its whole cache as soon as the two shapes' bounds stop overlapping, even though the
	// point is still inside the retention threshold. Touching bounds count as overlapping.
	TEST_CASE("ManifoldCache - Box/box releases the cache when the bounds stop overlapping", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;
		FScopedCVar<bool> BoxBoxScope(TEXT("p.Chaos.Collision.ManifoldCache.BoxBox"), true);

		FBoxBoxManifoldCacheTestScene Scene(FVec3(100, 100, 100));
		Scene.MakeConstraint(7.0, 5.0f);

		const FRigidTransform3 Box1Transform(FVec3(0, 0, -100), FRotation3::FromIdentity());
		const FContactPoint Penetrating[] = { MakeCandidate(FVec3(0, 0, -100), FVec3(0, 0, 100), FVec3(0, 0, 1), -1.0) };
		Scene.StepWithCandidates(FRigidTransform3(FVec3(0, 0, 99), FRotation3::FromIdentity()), Box1Transform, Penetrating);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 1);

		// Faces touching: the bounds still overlap and the point is retained at zero separation
		Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 100), FRotation3::FromIdentity()), Box1Transform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 1);

		// A 2 cm gap: separation 2 is inside the threshold of 5, but the bounds no longer overlap
		Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 102), FRotation3::FromIdentity()), Box1Transform);
		CHECK(Scene.Constraint.NumManifoldPoints() == 0);
	}

	// When a box/box point drops, the last point moves into its slot and the points in between keep their index,
	// which is the order the solver visits them in. Three points A, B, C; box 0 tilts about C so only A separates.
	TEST_CASE("ManifoldCache - Box/box drop moves the last point into the freed slot", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;
		FScopedCVar<bool> BoxBoxScope(TEXT("p.Chaos.Collision.ManifoldCache.BoxBox"), true);

		FBoxBoxManifoldCacheTestScene Scene(FVec3(100, 100, 100));
		Scene.MakeConstraint(7.0, 5.0f);

		const FRigidTransform3 Box1Transform(FVec3(0, 0, -100), FRotation3::FromIdentity());
		const FRigidTransform3 FlatTransform(FVec3(0, 0, 99), FRotation3::FromIdentity());
		const FVec3 Normal = FVec3(0, 0, 1);

		// Anchors further apart than the match radius, so each candidate takes its own slot in candidate order
		const FContactPoint Candidates[] =
		{
			MakeCandidate(FVec3(80, 0, -100), FVec3(80, 0, 100), Normal, -1.0),	// A
			MakeCandidate(FVec3(10, 0, -100), FVec3(10, 0, 100), Normal, -1.0),	// B
			MakeCandidate(FVec3(0, 0, -100), FVec3(0, 0, 100), Normal, -1.0),	// C
		};
		Scene.StepWithCandidates(FlatTransform, Box1Transform, Candidates);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 3);

		// Tilt box 0 about the y axis through C's anchor: a point x cm out rises by x * sin(angle). A rises 8 cm to a
		// separation of 7, past the threshold; B rises 1 cm; C stays. Only A drops.
		const FReal SinAngle = 0.1;
		const FRotation3 Tilt = FRotation3::FromAxisAngle(FVec3(0, 1, 0), -FMath::Asin(SinAngle));
		const FVec3 AnchorCWorld(0, 0, -1);
		const FVec3 AnchorCLocal(0, 0, -100);
		const FRigidTransform3 TiltedTransform(AnchorCWorld - Tilt.RotateVector(AnchorCLocal), Tilt);
		Scene.StepWithoutNarrowPhase(TiltedTransform, Box1Transform);

		REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
		// C took A's slot, B kept its own
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(0.0f, Tolerance));
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[1].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(10.0f, Tolerance));
	}

	namespace
	{
		// A candidate whose separation at the identity transforms is Phi with no lateral offset, so maintenance keeps it
		// with exactly that separation
		FContactPoint MakeRetainedCandidate(const FVec3& ShapeContactPoint0, const FReal Phi, const FVec3& Normal = FVec3(0, 0, 1))
		{
			return MakeCandidate(ShapeContactPoint0, ShapeContactPoint0 - Phi * Normal, Normal, Phi);
		}

		// A constraint with a retention threshold of 1, so anchors 10 apart never match each other
		void MakeSlotRulesConstraint(FManifoldCacheTestScene& Scene, const EContactShapesType ShapesType = EContactShapesType::SphereBox)
		{
			Scene.GetSphereShape()->SetManifoldCacheRetentionOverride(1.0f);
			Scene.GetBoxShape()->SetManifoldCacheRetentionOverride(1.0f);
			Scene.MakeConstraint(20.0, true, RetentionScale, ShapesType);
			REQUIRE(Scene.Constraint.GetUseManifoldCache());
		}

		void StepWithCandidatesAtIdentity(FManifoldCacheTestScene& Scene, const TArrayView<const FContactPoint>& Candidates)
		{
			Scene.StepWithCandidates(FRigidTransform3::Identity, FRigidTransform3::Identity, Candidates);
		}

		// Adds a point the way a contact modification callback does: outside the merge path, without a frozen normal
		void AddPointAsModificationCallback(FPBDCollisionConstraint& Constraint, const FVec3& WorldPos0, const FReal Phi)
		{
			FPBDCollisionConstraint* ConstraintPtr = &Constraint;
			FCollisionContactModifier Modifier(MakeArrayView(&ConstraintPtr, 1), FReal(1.0 / 60.0));
			FContactPairModifier PairModifier(&Constraint, Modifier);
			const FVec3 WorldNormal(0, 0, 1);
			PairModifier.AddContact(WorldPos0, WorldPos0 - Phi * WorldNormal, WorldNormal);
		}

		void CheckSlotAnchors(const FPBDCollisionConstraint& Constraint, const TArray<FVec3>& ExpectedAnchors)
		{
			REQUIRE(Constraint.NumManifoldPoints() == ExpectedAnchors.Num());
			for (int32 PointIndex = 0; PointIndex < ExpectedAnchors.Num(); ++PointIndex)
			{
				CAPTURE(PointIndex);
				CHECK(Constraint.GetManifoldPoints()[PointIndex].ContactPoint.ShapeContactPoints[0].Equals(FVec3f(ExpectedAnchors[PointIndex]), Tolerance));
			}
		}

		// The corners of a 10 x 10 square in slots 0..3
		const FVec3 SquareAnchors[4] = { FVec3(0, 0, 0), FVec3(10, 0, 0), FVec3(10, 10, 0), FVec3(0, 10, 0) };

		// Fills the cache with the square corners at the given separations, then merges the candidate
		void EvictFromSquare(FManifoldCacheTestScene& Scene, const FReal (&CachedPhis)[4], const FVec3& CandidateAnchor, const FReal CandidatePhi)
		{
			MakeSlotRulesConstraint(Scene);
			FContactPoint Cached[4];
			for (int32 SlotIndex = 0; SlotIndex < 4; ++SlotIndex)
			{
				Cached[SlotIndex] = MakeRetainedCandidate(SquareAnchors[SlotIndex], CachedPhis[SlotIndex]);
			}
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Cached));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 4);

			const FContactPoint Candidate[] = { MakeRetainedCandidate(CandidateAnchor, CandidatePhi) };
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Candidate));
		}

		// Four points at x = 0, 10, 20, 30. The points in slots listed in DropSlots get a +Z normal and the others a -Z
		// normal, all at zero separation, so lifting the sphere by 2 drops exactly the listed slots (threshold 1).
		void DropSlotsFromFour(FManifoldCacheTestScene& Scene, const TArray<int32>& DropSlots, const bool bAddCallbackPoint)
		{
			MakeSlotRulesConstraint(Scene);
			FContactPoint Cached[4];
			for (int32 SlotIndex = 0; SlotIndex < 4; ++SlotIndex)
			{
				const FVec3 Normal = DropSlots.Contains(SlotIndex) ? FVec3(0, 0, 1) : FVec3(0, 0, -1);
				Cached[SlotIndex] = MakeRetainedCandidate(FVec3(10.0 * SlotIndex, 0, 0), 0.0, Normal);
			}
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Cached));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 4);

			if (bAddCallbackPoint)
			{
				AddPointAsModificationCallback(Scene.Constraint, FVec3(100, 0, 0), -1.0);
				REQUIRE(Scene.Constraint.NumManifoldPoints() == 5);
			}

			Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 2), FRotation3::FromIdentity()), FRigidTransform3::Identity);
		}

		TArray<FVec3> AnchorsOfSlots(const TArray<int32>& Slots)
		{
			TArray<FVec3> Anchors;
			for (const int32 Slot : Slots)
			{
				Anchors.Add(FVec3(10.0 * Slot, 0, 0));
			}
			return Anchors;
		}
	}

	TEST_CASE("ManifoldCache - Slot rule switches are disabled by default", "[Chaos][Collision][ManifoldCache][unit]")
	{
		IConsoleVariable* SlotRulesCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"));
		REQUIRE(SlotRulesCVar != nullptr);
		CHECK_FALSE(SlotRulesCVar->GetBool());

		IConsoleVariable* MaintainBeforeMergeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Collision.ManifoldCache.MaintainBeforeMergeForBoxPairs"));
		REQUIRE(MaintainBeforeMergeCVar != nullptr);
		CHECK_FALSE(MaintainBeforeMergeCVar->GetBool());
	}

	// With FixedPairingEvictionAndSwapRemoveOnDrop, slot i scores |(q - p_a) x (p_d - p_b)|^2 (a < b < d the other slots),
	// the deepest cached point scores 0 when it is deeper than the candidate, and the lowest slot with the maximum score is
	// replaced
	TEST_CASE("ManifoldCache - Fixed pairing eviction chooses the replaced slot", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));

		SECTION("Candidate deepest: no protected slot, the maximum score is replaced")
		{
			// Scores 2500, 2500, 2500, 10000
			const FReal Phis[4] = { -1.0, -1.0, -1.0, -1.0 };
			EvictFromSquare(Scene, Phis, FVec3(-10, 5, 0), -5.0);
			CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], SquareAnchors[2], FVec3(-10, 5, 0) });
		}

		SECTION("A cached point as deep as the candidate is not protected")
		{
			const FReal Phis[4] = { -1.0, -1.0, -1.0, -5.0 };
			EvictFromSquare(Scene, Phis, FVec3(-10, 5, 0), -5.0);
			CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], SquareAnchors[2], FVec3(-10, 5, 0) });
		}

		SECTION("The deepest cached point is kept while another score is above 0")
		{
			// Slot 3 would score 10000 but is protected; the others tie at 2500 and the lowest wins
			const FReal Phis[4] = { -1.0, -1.0, -1.0, -5.0 };
			EvictFromSquare(Scene, Phis, FVec3(-10, 5, 0), -1.0);
			CheckSlotAnchors(Scene.Constraint, { FVec3(-10, 5, 0), SquareAnchors[1], SquareAnchors[2], SquareAnchors[3] });
		}

		SECTION("Equal maximum scores choose the lowest slot")
		{
			// Scores 0, 0, 10000, 10000
			const FReal Phis[4] = { -1.0, -1.0, -1.0, -1.0 };
			EvictFromSquare(Scene, Phis, FVec3(-10, 0, 0), -5.0);
			CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], FVec3(-10, 0, 0), SquareAnchors[3] });
		}

		SECTION("Worked example: the candidate replaces slot 2")
		{
			// Slot 0 is protected; scores 0, 2500, 10000, 2500
			const FReal Phis[4] = { -1.0, -1.0, -1.0, -1.0 };
			EvictFromSquare(Scene, Phis, FVec3(5, 5, 0), -0.5);
			CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], FVec3(5, 5, 0), SquareAnchors[3] });
		}
	}

	// All anchors on one line: every score is 0 and slot 0 is replaced, also when slot 0 holds the protected point
	TEST_CASE("ManifoldCache - Fixed pairing eviction replaces slot 0 when all anchors are collinear", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);

		const FReal Slot0Phi = GENERATE(-1.0, -5.0);
		CAPTURE(Slot0Phi);

		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		MakeSlotRulesConstraint(Scene);
		const FContactPoint Cached[] =
		{
			MakeRetainedCandidate(FVec3(0, 0, 0), Slot0Phi),
			MakeRetainedCandidate(FVec3(10, 0, 0), -1.0),
			MakeRetainedCandidate(FVec3(20, 0, 0), -1.0),
			MakeRetainedCandidate(FVec3(30, 0, 0), -1.0),
		};
		StepWithCandidatesAtIdentity(Scene, MakeArrayView(Cached));
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 4);

		const FContactPoint Candidate[] = { MakeRetainedCandidate(FVec3(40, 0, 0), -2.0) };
		StepWithCandidatesAtIdentity(Scene, MakeArrayView(Candidate));
		CheckSlotAnchors(Scene.Constraint, { FVec3(40, 0, 0), FVec3(10, 0, 0), FVec3(20, 0, 0), FVec3(30, 0, 0) });
	}

	// With FixedPairingEvictionAndSwapRemoveOnDrop, maintenance visits the slots from the last down and moves the current
	// last point into the slot of a dropped point. Without it, the later points shift down.
	TEST_CASE("ManifoldCache - Swap remove on drop orders the surviving slots", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));

		SECTION("Only slot 1 drops")
		{
			DropSlotsFromFour(Scene, { 1 }, false);
			CheckSlotAnchors(Scene.Constraint, AnchorsOfSlots({ 0, 3, 2 }));
		}

		SECTION("Slots 1 and 3 drop")
		{
			DropSlotsFromFour(Scene, { 1, 3 }, false);
			CheckSlotAnchors(Scene.Constraint, AnchorsOfSlots({ 0, 2 }));
		}

		SECTION("Only slot 0 drops")
		{
			DropSlotsFromFour(Scene, { 0 }, false);
			CheckSlotAnchors(Scene.Constraint, AnchorsOfSlots({ 3, 1, 2 }));
		}

		SECTION("A callback-added point after the cached points is removed first")
		{
			DropSlotsFromFour(Scene, { 1 }, true);
			CheckSlotAnchors(Scene.Constraint, AnchorsOfSlots({ 0, 3, 2 }));
		}

		// A moved point keeps its frozen normal and the phi bookkeeping follows the survivors
		for (int32 PointIndex = 0; PointIndex < Scene.Constraint.NumManifoldPoints(); ++PointIndex)
		{
			CHECK(GetWorldNormal(Scene.Constraint, PointIndex).Equals(FVec3(0, 0, -1), Tolerance));
			CHECK_THAT(Scene.Constraint.GetManifoldPoints()[PointIndex].ContactPoint.Phi, Catch::Matchers::WithinAbs(-2.0, Tolerance));
		}
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
	}

	TEST_CASE("ManifoldCache - Without the slot rules a drop shifts the later slots down", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
		DropSlotsFromFour(Scene, { 1 }, false);
		CheckSlotAnchors(Scene.Constraint, AnchorsOfSlots({ 0, 2, 3 }));
	}

	// With the slot rules on, a point added by a modification callback on the previous step takes no part in
	// the merge: it is removed before the first candidate, so it neither fills the cap nor is matched or evicted
	TEST_CASE("ManifoldCache - Slot rules exclude callback-added points from the merge", "[Chaos][Collision][ManifoldCache][unit]")
	{
		SECTION("Eviction chooses among the cached points only")
		{
			FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			MakeSlotRulesConstraint(Scene);
			const FContactPoint Cached[] =
			{
				MakeRetainedCandidate(SquareAnchors[0], -1.0),
				MakeRetainedCandidate(SquareAnchors[1], -1.0),
				MakeRetainedCandidate(SquareAnchors[2], -1.0),
				MakeRetainedCandidate(SquareAnchors[3], -1.0),
			};
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Cached));
			AddPointAsModificationCallback(Scene.Constraint, FVec3(100, 100, 0), -10.0);
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 5);

			const FContactPoint Candidate[] = { MakeRetainedCandidate(FVec3(5, 5, 0), -0.5) };
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Candidate));
			CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], FVec3(5, 5, 0), SquareAnchors[3] });
		}

		SECTION("The candidate is appended after three cached points")
		{
			const bool bSlotRules = GENERATE(false, true);
			CAPTURE(bSlotRules);
			FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), bSlotRules);

			FManifoldCacheTestScene Scene(50.0, FVec3(100, 100, 100));
			MakeSlotRulesConstraint(Scene);
			const FContactPoint Cached[] =
			{
				MakeRetainedCandidate(SquareAnchors[0], -1.0),
				MakeRetainedCandidate(SquareAnchors[1], -1.0),
				MakeRetainedCandidate(SquareAnchors[2], -1.0),
			};
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Cached));
			AddPointAsModificationCallback(Scene.Constraint, SquareAnchors[3], -1.0);
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 4);

			const FContactPoint Candidate[] = { MakeRetainedCandidate(FVec3(20, 20, 0), -1.0) };
			StepWithCandidatesAtIdentity(Scene, MakeArrayView(Candidate));

			if (!bSlotRules)
			{
				// The callback-added point fills the cap, so the candidate evicts slot 2 by the area rule; maintenance then
				// removes the callback-added point
				CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], FVec3(20, 20, 0) });
			}
			else
			{
				CheckSlotAnchors(Scene.Constraint, { SquareAnchors[0], SquareAnchors[1], SquareAnchors[2], FVec3(20, 20, 0) });
			}
		}
	}

	// The box/box drop order is the same with and without FixedPairingEvictionAndSwapRemoveOnDrop
	TEST_CASE("ManifoldCache - Box/box drop order does not depend on the slot rules", "[Chaos][Collision][ManifoldCache][unit]")
	{
		using namespace Chaos::LowLevelTest;
		FScopedCVar<bool> BoxBoxScope(TEXT("p.Chaos.Collision.ManifoldCache.BoxBox"), true);
		const bool bSlotRules = GENERATE(false, true);
		CAPTURE(bSlotRules);
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), bSlotRules);

		FBoxBoxManifoldCacheTestScene Scene(FVec3(100, 100, 100));
		Scene.MakeConstraint(7.0, 5.0f);

		const FRigidTransform3 Box1Transform(FVec3(0, 0, -100), FRotation3::FromIdentity());
		const FRigidTransform3 FlatTransform(FVec3(0, 0, 99), FRotation3::FromIdentity());
		const FVec3 Normal = FVec3(0, 0, 1);
		const FContactPoint Candidates[] =
		{
			MakeCandidate(FVec3(80, 0, -100), FVec3(80, 0, 100), Normal, -1.0),
			MakeCandidate(FVec3(10, 0, -100), FVec3(10, 0, 100), Normal, -1.0),
			MakeCandidate(FVec3(0, 0, -100), FVec3(0, 0, 100), Normal, -1.0),
		};
		Scene.StepWithCandidates(FlatTransform, Box1Transform, Candidates);
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 3);

		// Tilt box 0 about the anchor at x = 0 so that only the point at x = 80 separates beyond the threshold
		const FReal SinAngle = 0.1;
		const FRotation3 Tilt = FRotation3::FromAxisAngle(FVec3(0, 1, 0), -FMath::Asin(SinAngle));
		const FRigidTransform3 TiltedTransform(FVec3(0, 0, -1) - Tilt.RotateVector(FVec3(0, 0, -100)), Tilt);
		Scene.StepWithoutNarrowPhase(TiltedTransform, Box1Transform);

		REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[0].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(0.0f, Tolerance));
		CHECK_THAT(Scene.Constraint.GetManifoldPoints()[1].ContactPoint.ShapeContactPoints[0].X, Catch::Matchers::WithinAbs(10.0f, Tolerance));
	}

	namespace
	{
		const FVec3 MaintainBeforeMergeAnchorP(0, 0, 0);
		const FVec3 MaintainBeforeMergeAnchorQ(10, 0, 0);
		const FVec3 MaintainBeforeMergeAnchorR(20, 0, 0);

		// A dynamic body with the given geometry against a static triangle mesh, with a box vs. triangle mesh constraint built
		// from each particle's first shape the way the midphase builds it: from the shape's leaf geometry and the leaf
		// transform relative to the particle
		class FBodyMeshManifoldCacheTestScene
		{
		public:
			FBodyMeshManifoldCacheTestScene(const FImplicitObjectPtr& BodyGeometry, const FImplicitObjectPtr& MeshGeometry)
				: Particles(UniqueIndices)
			{
				BodyHandle = Particles.CreateDynamicParticles(1)[0];
				MeshHandle = Particles.CreateStaticParticles(1)[0];
				BodyHandle->SetGeometry(BodyGeometry);
				MeshHandle->SetGeometry(MeshGeometry);
			}

			// A retention threshold of 1 on both shapes, so anchors 10 apart never match each other
			void MakeConstraint()
			{
				FShapeInstance* BodyShape = BodyHandle->ShapeInstances()[0].Get();
				FShapeInstance* MeshShape = MeshHandle->ShapeInstances()[0].Get();
				BodyShape->SetManifoldCacheRetentionOverride(1.0f);
				MeshShape->SetManifoldCacheRetentionOverride(1.0f);

				const bool bUseManifold = true;
				Constraint = FPBDCollisionConstraint();
				FPBDCollisionConstraint::Make(
					BodyHandle, BodyShape->GetLeafGeometry(), BodyShape, nullptr, BodyShape->GetLeafRelativeTransform(),
					MeshHandle, MeshShape->GetLeafGeometry(), MeshShape, nullptr, MeshShape->GetLeafRelativeTransform(),
					20.0, bUseManifold, EContactShapesType::BoxTriMesh, Constraint);
				Constraint.InitManifoldCache(RetentionScale);
				REQUIRE(Constraint.GetUseManifoldCache());
			}

			// One tick where hand-built candidates stand in for the narrow phase output; the mesh shape stays at the identity
			void StepWithCandidates(const FRigidTransform3& BodyShapeTransform, const TArrayView<const FContactPoint>& Candidates)
			{
				Constraint.SetShapeWorldTransforms(BodyShapeTransform, FRigidTransform3::Identity);
				Constraint.SetOneShotManifoldContacts(Candidates);
				Constraint.UpdateManifoldCache();
			}

			// One tick where the narrow phase is skipped for the pair: cache maintenance still runs on the current transforms
			void StepWithoutNarrowPhase(const FRigidTransform3& BodyShapeTransform)
			{
				Constraint.SetShapeWorldTransforms(BodyShapeTransform, FRigidTransform3::Identity);
				Constraint.UpdateManifoldCache();
			}

			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles;
			FPBDRigidParticleHandle* BodyHandle = nullptr;
			FGeometryParticleHandle* MeshHandle = nullptr;
			FPBDCollisionConstraint Constraint;
		};

		const FVec3 BodyBoxHalfExtents(50, 50, 50);

		FImplicitObjectPtr MakeCentredBox()
		{
			return MakeImplicitObjectPtr<TBox<FReal, 3>>(-BodyBoxHalfExtents, BodyBoxHalfExtents);
		}

		// A centred box inside a transformed geometry wrapper
		FImplicitObjectPtr MakeTransformedBox(const FRigidTransform3& Transform)
		{
			return MakeImplicitObjectPtr<TImplicitObjectTransformed<FReal, 3>>(MakeCentredBox(), Transform);
		}

		FImplicitObjectPtr MakeMeshSlab(const FVec3& VertexOffset = FVec3(0))
		{
			return MakeTrimeshSlab(200.0, 100.0, 2, FVec3(1), VertexOffset);
		}

		// The body and mesh geometry of a selection rule case, and whether the rule selects the pair
		struct FMaintainBeforeMergeCase
		{
			const TCHAR* Name;
			FImplicitObjectPtr BodyGeometry;
			FImplicitObjectPtr MeshGeometry;
			bool bSelected;
		};

		FImplicitObjectPtr MakeCentredSphere()
		{
			return MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0), 50.0);
		}

		FMaintainBeforeMergeCase MakeMaintainBeforeMergeCase(const int32 CaseIndex)
		{
			switch (CaseIndex)
			{
			case 0:
				return { TEXT("Centred box against a mesh"), MakeCentredBox(), MakeMeshSlab(), true };
			case 1:
				return { TEXT("Box offset by 66 cm from the particle origin against a mesh"), MakeTransformedBox(FRigidTransform3(FVec3(66, 0, 0), FRotation3::FromIdentity())), MakeMeshSlab(), true };
			case 2:
				return { TEXT("Rotated box in a transformed wrapper against a mesh"), MakeTransformedBox(FRigidTransform3(FVec3(0), FRotation3::FromAxisAngle(FVec3(0, 0, 1), FMath::DegreesToRadians(FReal(45))))), MakeMeshSlab(), true };
			case 3:
				return { TEXT("Unrotated box with off-centre min and max against a mesh"), MakeImplicitObjectPtr<TBox<FReal, 3>>(FVec3(66, 0, 0) - BodyBoxHalfExtents, FVec3(66, 0, 0) + BodyBoxHalfExtents), MakeMeshSlab(), true };
			case 4:
				return { TEXT("Centred sphere against a box"), MakeCentredSphere(), MakeCentredBox(), true };
			case 5:
				return { TEXT("Box against a box"), MakeCentredBox(), MakeCentredBox(), true };
			case 6:
				return { TEXT("Centred sphere against a mesh"), MakeCentredSphere(), MakeMeshSlab(), false };
			case 7:
				return { TEXT("Sphere with a 66 cm centre against a mesh"), MakeImplicitObjectPtr<TSphere<FReal, 3>>(FVec3(0, 0, 66), 50.0), MakeMeshSlab(), false };
			case 8:
				return { TEXT("Sphere against a sphere"), MakeCentredSphere(), MakeCentredSphere(), false };
			default:
				check(false);
				return { TEXT("Invalid"), nullptr, nullptr, false };
			}
		}

		// Caches [P, Q] at the identity transforms. The next step raises the body shape by 2: P (normal +X) then fails the
		// lateral drift test (threshold 1) and Q (normal -Z) stays at a separation of -2. That step merges one candidate at
		// CandidateAnchor, penetrating by 1 along -Z.
		void RunMaintainBeforeMergeStep(FBodyMeshManifoldCacheTestScene& Scene, const FVec3& CandidateAnchor)
		{
			Scene.MakeConstraint();
			const FContactPoint Cached[] =
			{
				MakeRetainedCandidate(MaintainBeforeMergeAnchorP, 0.0, FVec3(1, 0, 0)),
				MakeRetainedCandidate(MaintainBeforeMergeAnchorQ, 0.0, FVec3(0, 0, -1)),
			};
			Scene.StepWithCandidates(FRigidTransform3::Identity, MakeArrayView(Cached));
			REQUIRE(Scene.Constraint.NumManifoldPoints() == 2);

			const FRigidTransform3 RaisedTransform(FVec3(0, 0, 2), FRotation3::FromIdentity());
			const FVec3 Normal(0, 0, -1);
			const FReal Phi = -1.0;
			const FVec3 WorldContact0 = RaisedTransform.TransformPositionNoScale(CandidateAnchor);
			const FContactPoint Candidate[] = { MakeCandidate(CandidateAnchor, WorldContact0 - Phi * Normal, Normal, Phi) };
			Scene.StepWithCandidates(RaisedTransform, MakeArrayView(Candidate));
		}
	}

	// With MaintainBeforeMergeForBoxPairs, a narrow phase step on a pair with a box runs maintenance, then the merge, then
	// maintenance again. Other pairs merge first.
	TEST_CASE("ManifoldCache - Maintain before merge drops points before the candidates are merged", "[Chaos][Collision][ManifoldCache][unit]")
	{
		const bool bSlotRules = GENERATE(false, true);
		CAPTURE(bSlotRules);
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), bSlotRules);
		FScopedCVar<bool> MaintainBeforeMergeScope(TEXT("p.Chaos.Collision.ManifoldCache.MaintainBeforeMergeForBoxPairs"), true);
		FScopedCVar<bool> ConvexMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"), true);

		SECTION("Selected pair: P drops before the merge and R is appended after Q")
		{
			FBodyMeshManifoldCacheTestScene Scene(MakeCentredBox(), MakeMeshSlab());
			RunMaintainBeforeMergeStep(Scene, MaintainBeforeMergeAnchorR);
			CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorQ, MaintainBeforeMergeAnchorR });
			CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
		}

		SECTION("Other pair: R is appended, then maintenance drops P")
		{
			FBodyMeshManifoldCacheTestScene Scene(MakeCentredSphere(), MakeMeshSlab());
			RunMaintainBeforeMergeStep(Scene, MaintainBeforeMergeAnchorR);
			if (bSlotRules)
			{
				CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorR, MaintainBeforeMergeAnchorQ });
			}
			else
			{
				CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorQ, MaintainBeforeMergeAnchorR });
			}
			CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
		}

		SECTION("Selected pair: a point dropped before the merge cannot be matched")
		{
			// The candidate lies within the match radius of P
			const FVec3 NearP(0.5, 0, 0);
			FBodyMeshManifoldCacheTestScene Scene(MakeCentredBox(), MakeMeshSlab());
			RunMaintainBeforeMergeStep(Scene, NearP);
			CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorQ, NearP });
			CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
		}

		SECTION("Other pair: the candidate matches P and takes its slot")
		{
			const FVec3 NearP(0.5, 0, 0);
			FBodyMeshManifoldCacheTestScene Scene(MakeCentredSphere(), MakeMeshSlab());
			RunMaintainBeforeMergeStep(Scene, NearP);
			CheckSlotAnchors(Scene.Constraint, { NearP, MaintainBeforeMergeAnchorQ });
			CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
		}
	}

	// A pair is selected when either shape is a box. A selected pair gives [Q, R], any other pair [R, Q].
	TEST_CASE("ManifoldCache - Maintain before merge selects pairs with a box", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
		FScopedCVar<bool> MaintainBeforeMergeScope(TEXT("p.Chaos.Collision.ManifoldCache.MaintainBeforeMergeForBoxPairs"), true);
		FScopedCVar<bool> ConvexMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"), true);

		const int32 CaseIndex = GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8);
		const FMaintainBeforeMergeCase Case = MakeMaintainBeforeMergeCase(CaseIndex);
		CAPTURE(CaseIndex);
		INFO(TCHAR_TO_UTF8(Case.Name));

		FBodyMeshManifoldCacheTestScene Scene(Case.BodyGeometry, Case.MeshGeometry);
		RunMaintainBeforeMergeStep(Scene, MaintainBeforeMergeAnchorR);
		if (Case.bSelected)
		{
			CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorQ, MaintainBeforeMergeAnchorR });
		}
		else
		{
			CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorR, MaintainBeforeMergeAnchorQ });
		}
	}

	TEST_CASE("ManifoldCache - Every pair merges first without the maintain before merge cvar", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
		FScopedCVar<bool> ConvexMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"), true);

		const int32 CaseIndex = GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8);
		const FMaintainBeforeMergeCase Case = MakeMaintainBeforeMergeCase(CaseIndex);
		CAPTURE(CaseIndex);
		INFO(TCHAR_TO_UTF8(Case.Name));

		FBodyMeshManifoldCacheTestScene Scene(Case.BodyGeometry, Case.MeshGeometry);
		RunMaintainBeforeMergeStep(Scene, MaintainBeforeMergeAnchorR);
		CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorR, MaintainBeforeMergeAnchorQ });
	}

	// A step without the narrow phase has no merge, so a selected pair gets the same single maintenance pass as any other pair
	TEST_CASE("ManifoldCache - Maintain before merge on a step without narrow phase", "[Chaos][Collision][ManifoldCache][unit]")
	{
		FScopedCVar<bool> SlotRulesScope(TEXT("p.Chaos.Collision.ManifoldCache.FixedPairingEvictionAndSwapRemoveOnDrop"), true);
		FScopedCVar<bool> MaintainBeforeMergeScope(TEXT("p.Chaos.Collision.ManifoldCache.MaintainBeforeMergeForBoxPairs"), true);
		FScopedCVar<bool> ConvexMeshScope(TEXT("p.Chaos.Collision.ManifoldCache.ConvexMesh"), true);
		const bool bBoxBody = GENERATE(false, true);
		CAPTURE(bBoxBody);

		const FImplicitObjectPtr BodyGeometry = bBoxBody ? MakeCentredBox() : MakeCentredSphere();
		FBodyMeshManifoldCacheTestScene Scene(BodyGeometry, MakeMeshSlab());
		Scene.MakeConstraint();
		const FContactPoint Cached[] =
		{
			MakeRetainedCandidate(MaintainBeforeMergeAnchorP, 0.0, FVec3(1, 0, 0)),
			MakeRetainedCandidate(MaintainBeforeMergeAnchorQ, 0.0, FVec3(0, 0, -1)),
			MakeRetainedCandidate(MaintainBeforeMergeAnchorR, 0.0, FVec3(0, 0, -1)),
		};
		Scene.StepWithCandidates(FRigidTransform3::Identity, MakeArrayView(Cached));
		REQUIRE(Scene.Constraint.NumManifoldPoints() == 3);

		Scene.StepWithoutNarrowPhase(FRigidTransform3(FVec3(0, 0, 2), FRotation3::FromIdentity()));
		CheckSlotAnchors(Scene.Constraint, { MaintainBeforeMergeAnchorR, MaintainBeforeMergeAnchorQ });
		CHECK_THAT(Scene.Constraint.GetPhi(), Catch::Matchers::WithinAbs(-2.0, Tolerance));
	}
} // namespace Chaos::Tests
