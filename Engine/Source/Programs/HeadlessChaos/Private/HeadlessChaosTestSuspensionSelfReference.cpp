// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for self-referencing suspension constraints - a constraint whose vehicle and ground particle
// are the same particle handle. Such a constraint produces an island graph edge with Node[0] ==
// Node[1], which corrupts FPBDIslandConstraint::NodeArrayIndices (UE-383666 / UE-296295 / UE-366963).
//
// Ordered from the narrowest reproduction to the most realistic:
//   SuspensionSameParticleTest.GroundParticleRejected      - same handle on both ends, no proxies
//   SuspensionClusterUnionGroundProxyRejected              - ChaosVehicles, ground given as a proxy
//   SuspensionClusterUnionGroundParticleRejected           - modular vehicle, ground set directly
//
// Every test here shares the SelfReferencingConstraints suite and instantiation name with the joint
// equivalents in HeadlessChaosTestJointSelfReference.cpp, so
// --gtest_filter=SelfReferencingConstraints* runs the whole set.

#include "HeadlessChaos.h"
#include "HeadlessChaosTestUtility.h"

#include "Chaos/Box.h"
#include "Chaos/ClusterCreationParameters.h"
#include "Chaos/ClusterUnionManager.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/PBDRigidParticles.h"
#include "Chaos/PBDSuspensionConstraintData.h"
#include "Chaos/PBDSuspensionConstraints.h"
#include "Chaos/PhysicsObjectInternal.h"
#include "ChaosSolversModule.h"
#include "HAL/IConsoleManager.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "PhysicsProxy/SuspensionConstraintProxy.h"
#include <atomic>
#include "Tests/WarnFilterScope.h"

namespace ChaosTest
{
	using namespace Chaos;

	namespace
	{
		/** Given a log name, verbosity and message, suppress and count each matching log containing the search string within the scope of this type */
		struct FCountedWarnFilterScope
		{
			FCountedWarnFilterScope(FName InLogName, ELogVerbosity::Type InVerbosity, const TCHAR* InSearchString)
				: WarnFilter([this, InLogName, InVerbosity, InSearchString](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
				{
					if (Verbosity != InVerbosity || Category != InLogName || FCString::Strstr(Message, InSearchString) == nullptr)
					{
						return false;
					}

					HitCount++;
					return true;
				})
			{
			}

			FCountedWarnFilterScope(const FCountedWarnFilterScope&) = delete;
			FCountedWarnFilterScope& operator=(const FCountedWarnFilterScope&) = delete;
			FCountedWarnFilterScope(FCountedWarnFilterScope&&) = delete;
			FCountedWarnFilterScope& operator=(FCountedWarnFilterScope&&) = delete;

			// Keep the atomic above the warn filter - it's required to be ready during the construction of the warn filter above.
			std::atomic<int32> HitCount{ 0 };
			FWarnFilterScope WarnFilter;
		};

		[[nodiscard]] static FCountedWarnFilterScope FilterWarnings(const FName InLogName, ELogVerbosity::Type InVerbosity, const TCHAR* InSearchString)
		{
			return FCountedWarnFilterScope(InLogName, InVerbosity, InSearchString);
		}

		/** Fixed step used throughout - large enough that the suspension spring does real work. */
		constexpr FReal SuspensionClusterUnionDt = 0.05;

		/** Advance the solver far enough for enqueued proxy/cluster commands to be consumed on the physics thread. */
		void FlushSolver(FPBDRigidsSolver* Solver, int32 NumSteps = 2)
		{
			for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
			{
				Solver->AdvanceAndDispatch_External(SuspensionClusterUnionDt);
				Solver->UpdateGameThreadStructures();
			}
		}

		/**
		 * A single-particle proxy only gets a clustered internal handle - and can therefore be absorbed
		 * into a cluster union at all - when this is enabled. FClusterUnionManager::HandleAddOperation
		 * silently filters out any particle whose CastToClustered() is null, so without this the union
		 * is created empty and the tests would assert on a setup they never actually built.
		 */
		struct FPromoteSingleParticlesToClusterScope
		{
			FPromoteSingleParticlesToClusterScope()
				: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.EnableOverrideSingleParticleTypeToCluster")))
				, bPrevious(CVar != nullptr && CVar->GetBool())
			{
				if (CVar != nullptr)
				{
					CVar->Set(true, ECVF_SetByCode);
				}
			}

			~FPromoteSingleParticlesToClusterScope()
			{
				if (CVar != nullptr)
				{
					CVar->Set(bPrevious, ECVF_SetByCode);
				}
			}

			bool IsValid() const { return CVar != nullptr; }

		private:
			IConsoleVariable* CVar;
			bool bPrevious;
		};

		/** A single rigid body standing in for one actor that can be merged into a cluster union. */
		FSingleParticlePhysicsProxy* CreateBodyProxy(FPBDRigidsSolver* Solver, const FVec3& Position)
		{
			constexpr FReal BodyExtent = 50;

			FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
			auto& Particle = Proxy->GetGameThreadAPI();
			FImplicitObjectPtr Geometry = FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-BodyExtent), FVec3(BodyExtent)));
			Particle.SetGeometry(Geometry);
			Solver->RegisterObject(Proxy);
			Particle.SetGravityEnabled(false);
			Particle.SetX(Position);
			SetCubeInertiaTensor(Particle, /*Dimension=*/2 * BodyExtent, /*Mass=*/1);
			SetParticleSimDataToCollide({ Proxy->GetParticle_LowLevel() });
			return Proxy;
		}

		/**
		 * A suspension constraint attached to a vehicle body, created the same way
		 * FChaosEngineInterface::CreateSuspension does it.
		 */
		FSuspensionConstraint* CreateSuspension(FPBDRigidsSolver* Solver, FSingleParticlePhysicsProxy* VehicleBodyProxy)
		{
			FSuspensionConstraint* Suspension = new FSuspensionConstraint();

			FPhysicsObjectHandle VehiclePhysicsObject = VehicleBodyProxy->GetPhysicsObject();
			Suspension->SetPhysicsBody(VehiclePhysicsObject);
			Suspension->SetLocation(FVec3(0, 0, -50));

			Suspension->SetEnabled(true);
			Suspension->SetMinLength(2);
			Suspension->SetMaxLength(5);
			Suspension->SetHardstopStiffness(1);
			Suspension->SetSpringStiffness(50);
			Suspension->SetSpringDamping(0.5);
			Suspension->SetAxis(FVec3(0, 0, 1));
			Suspension->SetNormal(FVec3(0, 0, 1));

			Solver->RegisterObject(Suspension);
			return Suspension;
		}

		/**
		 * A vehicle body and a second actor (a trailer, a welded prop, ...) fused into one cluster union,
		 * with a suspension constraint on the vehicle body - plus a road body left outside the union.
		 *
		 * Because FSuspensionConstraintPhysicsProxy::InitializeOnPhysicsThread root-resolves the vehicle
		 * body via GetRootParticle, the constraint's vehicle particle is the cluster union's shared
		 * InternalCluster, not the vehicle body particle itself. That is what makes a ground hit on the
		 * *other* member of the union degenerate.
		 */
		struct FClusterUnionVehicle
		{
			FPBDRigidsSolver* Solver = nullptr;
			FSingleParticlePhysicsProxy* VehicleBodyProxy = nullptr;
			FSingleParticlePhysicsProxy* MergedPropProxy = nullptr;
			FSingleParticlePhysicsProxy* RoadProxy = nullptr;
			FClusterUnionPhysicsProxy* ClusterUnionProxy = nullptr;
			FSuspensionConstraint* Suspension = nullptr;
			FSuspensionConstraintPhysicsProxy* SuspensionProxy = nullptr;

			void Build(FPBDRigidsSolver* InSolver)
			{
				Solver = InSolver;

				VehicleBodyProxy = CreateBodyProxy(Solver, FVec3(0, 0, 100));
				MergedPropProxy = CreateBodyProxy(Solver, FVec3(100, 0, 100));
				RoadProxy = CreateBodyProxy(Solver, FVec3(0, 0, 0));
				FlushSolver(Solver);

				FClusterCreationParameters ClusterParameters;
				FClusterUnionInitData ClusterUnionInitData;
				ClusterUnionInitData.UserData = nullptr;
				ClusterUnionInitData.InitialTransform = FTransform::Identity;

				ClusterUnionProxy = new FClusterUnionPhysicsProxy(nullptr, ClusterParameters, ClusterUnionInitData);
				ClusterUnionProxy->Initialize_External();
				Solver->RegisterObject(ClusterUnionProxy);

				// Flush before adding: AddPhysicsObjects_External enqueues a command that reads
				// ClusterUnionIndex, which is only assigned once Initialize_Internal has run.
				FlushSolver(Solver);

				ClusterUnionProxy->AddPhysicsObjects_External({ VehicleBodyProxy->GetPhysicsObject(), MergedPropProxy->GetPhysicsObject() });
				FlushSolver(Solver);

				Suspension = CreateSuspension(Solver, VehicleBodyProxy);
				FlushSolver(Solver);

				SuspensionProxy = Suspension->GetProxy<FSuspensionConstraintPhysicsProxy>();
			}

			/**
			 * Check the fixture really produced the degenerate arrangement, so a test that passes is
			 * passing for the right reason: the suspension's vehicle particle is the shared
			 * InternalCluster, and the prop - a distinct particle on the game thread - root-resolves
			 * onto that very same particle.
			 */
			void ExpectDegenerateSetupOnPhysicsThread() const
			{
				FSuspensionConstraintPhysicsProxy* LocalSuspensionProxy = SuspensionProxy;
				FClusterUnionPhysicsProxy* LocalClusterUnionProxy = ClusterUnionProxy;
				FSingleParticlePhysicsProxy* LocalMergedPropProxy = MergedPropProxy;

				Solver->EnqueueCommandImmediate([LocalSuspensionProxy, LocalClusterUnionProxy, LocalMergedPropProxy]()
					{
						const FPBDSuspensionConstraintHandle* Handle = LocalSuspensionProxy->GetHandle();
						EXPECT_NE(Handle, nullptr);
						if (Handle == nullptr)
						{
							return;
						}

						FGeometryParticleHandle* InternalCluster = LocalClusterUnionProxy->GetParticle_Internal();
						EXPECT_NE(InternalCluster, nullptr);
						EXPECT_EQ(Handle->GetVehicleParticle(), InternalCluster);

						const FPhysicsObjectHandle PropPhysicsObject = LocalMergedPropProxy->GetPhysicsObject();
						EXPECT_NE(PropPhysicsObject, nullptr);
						if (PropPhysicsObject != nullptr)
						{
							EXPECT_EQ(PropPhysicsObject->GetRootParticle<EThreadContext::Internal>(), InternalCluster);
						}
					});
				FlushSolver(Solver);
			}

			void Destroy()
			{
				Solver->UnregisterObject(Suspension);
				Solver->UnregisterObject(ClusterUnionProxy);
				Solver->UnregisterObject(RoadProxy);
				Solver->UnregisterObject(MergedPropProxy);
				Solver->UnregisterObject(VehicleBodyProxy);
				FlushSolver(Solver);
			}
		};
	}

	/**
	 * The narrowest form of the degenerate case: suspension constraints built directly on the evolution
	 * with the same particle handle on both ends, no cluster union or proxies involved. This is the
	 * lower bound on what has to be rejected - if a self-referencing constraint survives here, the
	 * cluster-union paths below cannot be safe either.
	 *
	 * Reproduces the self-referencing edge condition (UE-383666) that corrupts
	 * FPBDIslandConstraint::NodeArrayIndices in FPBDIslandManager::UnbindEdgeFromNodes.
	 *
	 * @param bSelfReferencingFirst Whether the self-referencing constraints are added to the
	 * constraint container before (true) or after (false) the cross-particle constraint. Order should
	 * not matter for a correct implementation, but it was not exercised before.
	 */
	template<typename TEvolution>
	void SuspensionSelfReferencingGroundParticle(bool bSelfReferencingFirst)
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
		TEvolution Evolution(Particles, PhysicalMaterials);
		InitEvolutionSettings(Evolution);

		// disable gravity
		Evolution.GetGravityForces().SetAcceleration(FVec3(0, 0, 0), 0);

		FPBDSuspensionSettings SuspensionSettings;
		SuspensionSettings.Enabled = true;
		SuspensionSettings.MinLength = 2.0f;
		SuspensionSettings.MaxLength = 5.0f;
		SuspensionSettings.HardstopStiffness = 1.0f;
		SuspensionSettings.SpringStiffness = 50.0f;
		SuspensionSettings.SpringDamping = 0.5f;
		SuspensionSettings.Axis = FVec3(0.0f, 0.0f, 1.0f);
		SuspensionSettings.Normal = FVec3(0.0f, 0.0f, 1.0f);
		SuspensionSettings.Target = FVec3(0, 0, 9);

		const int32 NumParticles = 3;
		TArray<FPBDRigidParticleHandle*> DynamicParticles = Evolution.CreateDynamicParticles(NumParticles);

		for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
		{
			FPBDRigidParticleHandle* Particle = DynamicParticles[ParticleIndex];
			Particle->SetX(FVec3(ParticleIndex * 100.0f, 0, 10));
			Particle->I() = TVec3<FRealSingle>(100.0f);
			Particle->InvI() = TVec3<FRealSingle>(1.0f / 100.0f);
			Evolution.EnableParticle(Particle);
		}

		FPBDSuspensionConstraints SuspensionConstraints;
		int32 ConstraintIndex = 0;

		// Each particle gets a suspension constraint connecting it to itself, so the constraint's
		// vehicle and ground particle are the same handle. Particle 0 also has the cross-particle
		// constraint below, so it ends up with two.
		auto AddSelfReferencingConstraints = [&SuspensionConstraints, &ConstraintIndex, &DynamicParticles, &SuspensionSettings, NumParticles]()
		{
			for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
			{
				SuspensionConstraints.AddConstraint(DynamicParticles[ParticleIndex], FVec3(0), SuspensionSettings);

				// Rejected, so the constraint is left with no ground at all rather than itself.
				{
					FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning, TEXT("Rejected suspension ground particle"));

					SuspensionConstraints.SetGroundParticle(ConstraintIndex, DynamicParticles[ParticleIndex]);
					EXPECT_EQ(WarningCapture.HitCount.load(), 1);
				}

				EXPECT_EQ(SuspensionConstraints.GetConstrainedParticles(ConstraintIndex)[1], nullptr);
				++ConstraintIndex;
			}
		};

		// Two distinct particles connected to each other through a suspension constraint.
		auto AddCrossParticleConstraint = [&SuspensionConstraints, &ConstraintIndex, &DynamicParticles, &SuspensionSettings]()
		{
			SuspensionConstraints.AddConstraint(DynamicParticles[0], FVec3(0), SuspensionSettings);
			SuspensionConstraints.SetGroundParticle(ConstraintIndex, DynamicParticles[1]);

			EXPECT_EQ(SuspensionConstraints.GetConstrainedParticles(ConstraintIndex)[1], DynamicParticles[1]);
			++ConstraintIndex;
		};

		if (bSelfReferencingFirst)
		{
			AddSelfReferencingConstraints();
			AddCrossParticleConstraint();
		}
		else
		{
			AddCrossParticleConstraint();
			AddSelfReferencingConstraints();
		}

		Evolution.AddConstraintContainer(SuspensionConstraints);

		for (int32 TimeIndex = 0; TimeIndex < 10; ++TimeIndex)
		{
			Evolution.AdvanceOneTimeStep(0.1);
			Evolution.EndFrame(0.1);
		}

		EXPECT_EQ(SuspensionConstraints.NumConstraints(), NumParticles + 1);
	}

	// Parameter selects whether the self-referencing constraints are added to the constraint
	// container before (true) or after (false) the cross-particle constraint, so the behaviour is
	// validated under both construction orders.
	//
	// This test was disabled under UE-390911 (CL 56726257) because the IslandManager ensure added in
	// CL 56657551 fires by design whenever a self-referencing constraint reaches the island graph, and
	// this test constructs exactly that case - so the ensure tripped and HeadlessChaos reported a
	// failure even though the behaviour under test was correct. It is re-enabled now that
	// FPBDSuspensionConstraints::SetGroundParticle rejects a ground particle equal to the constraint's
	// own vehicle particle, which puts the self-referencing constraints out of reach of the graph.
	class SuspensionSameParticleTest : public ::testing::TestWithParam<bool>
	{
	};

	TEST_P(SuspensionSameParticleTest, GroundParticleRejected)
	{
		const bool bSelfReferencingFirst = GetParam();
		ChaosTest::SuspensionSelfReferencingGroundParticle<FPBDRigidsEvolutionGBF>(bSelfReferencingFirst);

		SUCCEED();
	}

	INSTANTIATE_TEST_SUITE_P(SelfReferencingConstraints, SuspensionSameParticleTest, ::testing::Bool());

	/**
	 * A wheel raycast hits a *different* actor that has been merged into the same cluster union as the
	 * vehicle, and the hit is reported through the suspension proxy as a single-particle ground proxy -
	 * the ChaosVehicles path (FPBDRigidsSolver::SetSuspensionTarget).
	 *
	 * The raw handles differ here: the prop's own particle is not the vehicle particle. They only
	 * collapse onto the same particle *after* root-resolution, which is exactly why
	 * FSuspensionConstraintPhysicsProxy::UpdateTargetOnPhysicsThread has to root-resolve the ground
	 * particle (it previously used GetHandle_LowLevel, which cannot see the collapse) and then reject
	 * it. An actor-level raycast ignore list cannot filter this hit, because the shape belongs to
	 * another actor while the particle behind it is shared.
	 *
	 * Expected behaviour: the ground particle is rejected and left null - the wheel reports no ground
	 * contact - rather than the vehicle particle being handed to itself as its own ground.
	 */
	GTEST_TEST(SelfReferencingConstraints, SuspensionClusterUnionGroundProxyRejected)
	{
		FPromoteSingleParticlesToClusterScope PromoteSingleParticlesToCluster;
		ASSERT_TRUE(PromoteSingleParticlesToCluster.IsValid());

		FChaosSolversModule* Module = FChaosSolversModule::GetModule();
		ASSERT_NE(Module, nullptr);

		FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/-1);
		ASSERT_NE(Solver, nullptr);

		FClusterUnionVehicle Vehicle;
		Vehicle.Build(Solver);
		ASSERT_NE(Vehicle.SuspensionProxy, nullptr);
		Vehicle.ExpectDegenerateSetupOnPhysicsThread();

		// The degenerate ground hit: the wheel raycast hit the prop's shape, but the prop resolves to
		// the vehicle's own cluster union root.
		FSuspensionConstraint* Suspension = Vehicle.Suspension;
		FSingleParticlePhysicsProxy* MergedPropProxy = Vehicle.MergedPropProxy;
		Solver->EnqueueCommandImmediate([Solver, Suspension, MergedPropProxy]()
			{
				FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning, TEXT("Rejected suspension ground particle"));

				Solver->SetSuspensionTarget(Suspension, FVec3(0, 0, 50), FVec3(0, 0, 1), /*Enabled=*/true, MergedPropProxy);
				EXPECT_EQ(WarningCapture.HitCount.load(), 1);
			});
		FlushSolver(Solver);

		FSuspensionConstraintPhysicsProxy* SuspensionProxy = Vehicle.SuspensionProxy;
		Solver->EnqueueCommandImmediate([SuspensionProxy]()
			{
				const FPBDSuspensionConstraintHandle* Handle = SuspensionProxy->GetHandle();
				if (Handle != nullptr)
				{
					EXPECT_EQ(Handle->GetGroundParticle(), nullptr);
					EXPECT_NE(Handle->GetVehicleParticle(), Handle->GetGroundParticle());
				}
			});
		FlushSolver(Solver);

		// Control case: a ground body outside the cluster union is a legitimate hit and must still be
		// accepted, so the guard above is not just rejecting every ground particle.
		FSingleParticlePhysicsProxy* RoadProxy = Vehicle.RoadProxy;
		Solver->EnqueueCommandImmediate([Solver, Suspension, RoadProxy]()
			{
				Solver->SetSuspensionTarget(Suspension, FVec3(0, 0, 50), FVec3(0, 0, 1), /*Enabled=*/true, RoadProxy);
			});
		FlushSolver(Solver);

		Solver->EnqueueCommandImmediate([SuspensionProxy, RoadProxy]()
			{
				const FPBDSuspensionConstraintHandle* Handle = SuspensionProxy->GetHandle();
				const FPhysicsObjectHandle RoadPhysicsObject = RoadProxy->GetPhysicsObject();
				if (Handle != nullptr && RoadPhysicsObject != nullptr)
				{
					EXPECT_NE(Handle->GetGroundParticle(), nullptr);
					EXPECT_EQ(Handle->GetGroundParticle(), RoadPhysicsObject->GetRootParticle<EThreadContext::Internal>());
				}
			});
		FlushSolver(Solver, 10);

		Vehicle.Destroy();
		Module->DestroySolver(Solver);
	}

	/**
	 * The modular-vehicle path, and the one that actually produces a self-referencing island edge
	 * (Node[0] == Node[1]) - the condition behind UE-383666 / UE-296295 / UE-366963.
	 *
	 * FModularVehicleSimulation resolves its wheel raycast hit to a particle itself and pushes it
	 * straight into FPBDSuspensionConstraints::SetGroundParticle on the physics thread, without going
	 * through the suspension proxy. When the vehicle body is part of a cluster union the union's
	 * geometry lives on the shared InternalCluster, so a hit on any member of the union resolves to
	 * that same InternalCluster - which is already the constraint's vehicle particle. Ground particle
	 * and vehicle particle are then literally the same handle.
	 *
	 * Expected behaviour: SetGroundParticle rejects it, so no self-referencing edge is ever handed to
	 * FPBDIslandManager. That second part is checked implicitly but strictly:
	 * FPBDIslandManager::CreateGraphEdge ensures on Node0 == Node1, and HeadlessChaos reports a tripped
	 * ensure as a test failure. The test keeps ticking afterwards because a self-referencing edge is
	 * removed and re-added on the following tick (via HasGroundParticleChanged), and it is that
	 * remove-then-re-add on a shared node that corrupts FPBDIslandConstraint::NodeArrayIndices.
	 */
	GTEST_TEST(SelfReferencingConstraints, SuspensionClusterUnionGroundParticleRejected)
	{
		FPromoteSingleParticlesToClusterScope PromoteSingleParticlesToCluster;
		ASSERT_TRUE(PromoteSingleParticlesToCluster.IsValid());

		FChaosSolversModule* Module = FChaosSolversModule::GetModule();
		ASSERT_NE(Module, nullptr);

		FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/-1);
		ASSERT_NE(Solver, nullptr);

		FClusterUnionVehicle Vehicle;
		Vehicle.Build(Solver);
		ASSERT_NE(Vehicle.SuspensionProxy, nullptr);
		Vehicle.ExpectDegenerateSetupOnPhysicsThread();

		// Hand the constraint its own vehicle particle as the ground particle, which is what the
		// modular vehicle's raycast resolution produces for a hit on any member of the cluster union.
		FSuspensionConstraintPhysicsProxy* SuspensionProxy = Vehicle.SuspensionProxy;
		Solver->EnqueueCommandImmediate([Solver, SuspensionProxy]()
			{
				FPBDSuspensionConstraintHandle* Handle = SuspensionProxy->GetHandle();
				if (Handle == nullptr)
				{
					return;
				}

				FGeometryParticleHandle* VehicleParticle = Handle->GetVehicleParticle();
				EXPECT_NE(VehicleParticle, nullptr);

				{
					FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning, TEXT("Rejected suspension ground particle"));
					Solver->GetSuspensionConstraints().SetGroundParticle(Handle->GetConstraintIndex(), VehicleParticle);

					EXPECT_EQ(WarningCapture.HitCount.load(), 1);
				}
			});
		FlushSolver(Solver);

		Solver->EnqueueCommandImmediate([SuspensionProxy]()
			{
				const FPBDSuspensionConstraintHandle* Handle = SuspensionProxy->GetHandle();
				if (Handle != nullptr)
				{
					EXPECT_EQ(Handle->GetGroundParticle(), nullptr);
					EXPECT_NE(Handle->GetVehicleParticle(), Handle->GetGroundParticle());
				}
			});

		// Tick well past the frame the ground particle was set: this is where the remove-then-re-add of
		// a self-referencing edge would corrupt the island graph.
		FlushSolver(Solver, 10);

		Vehicle.Destroy();
		Module->DestroySolver(Solver);
	}
}
