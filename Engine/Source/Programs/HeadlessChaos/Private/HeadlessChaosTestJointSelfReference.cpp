// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for self-referencing joint constraints - a joint whose two ends are the same particle handle.
// Such a constraint produces an island graph edge with Node[0] == Node[1], which corrupts
// FPBDIslandConstraint::NodeArrayIndices (UE-383666 / UE-296295 / UE-366963).
//
//   JointSameParticleTest.AddConstraintRejected      - refused at the Chaos joint API
//   JointCreateConstraintTest.ReturnsNullHandle      - the evolution copes with that refusal
//   JointClusterUnionRootCollapseRejected            - two actors collapsed onto one root particle

#include "HeadlessChaos.h"
#include "HeadlessChaosTestUtility.h"

#include "Chaos/Box.h"
#include "Chaos/ClusterCreationParameters.h"
#include "Chaos/ClusterUnionManager.h"
#include "Chaos/PBDJointConstraintData.h"
#include "Chaos/PBDJointConstraints.h"
#include "Chaos/PBDRigidParticles.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/PhysicsObjectInternal.h"
#include "Chaos/Utilities.h"
#include "ChaosSolversModule.h"
#include "HAL/IConsoleManager.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/JointConstraintProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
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
	}

	/**
	 * A joint whose two ends resolve to the same particle is rejected by
	 * FPBDJointConstraints::AddConstraint, so it is never created and can never reach the island graph.
	 *
	 * @param bSelfReferencingFirst Whether the self-referencing joints are offered to the container
	 * before (true) or after (false) the cross-particle joint. Rejecting one must not disturb the
	 * indices or handles of the joints around it, in either order.
	 */
	template<typename TEvolution>
	void JointSelfReferencingAddConstraint(bool bSelfReferencingFirst)
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
		TEvolution Evolution(Particles, PhysicalMaterials);
		InitEvolutionSettings(Evolution);

		// disable gravity
		Evolution.GetGravityForces().SetAcceleration(FVec3(0, 0, 0), 0);

		const int32 NumParticles = 3;
		TArray<FPBDRigidParticleHandle*> DynamicParticles = Evolution.CreateDynamicParticles(NumParticles);

		for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
		{
			FPBDRigidParticleHandle* Particle = DynamicParticles[ParticleIndex];
			Particle->SetX(FVec3(ParticleIndex * 100.0f, 0, 0));
			Evolution.EnableParticle(Particle);
		}

		FPBDJointConstraints JointConstraints;

		auto AddSelfReferencingJoints = [&JointConstraints, &DynamicParticles, NumParticles]()
		{
			for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
			{
				TVec2<TGeometryParticleHandle<FReal, 3>*> SelfJoint = { DynamicParticles[ParticleIndex], DynamicParticles[ParticleIndex] };
				const FParticlePair SelfPair = { DynamicParticles[0], DynamicParticles[0] };
				{
					FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning,
						TEXT("Rejected joint constraint: both ends resolve to the same particle"));

					EXPECT_EQ(JointConstraints.AddConstraint(SelfJoint, FRigidTransform3(FVec3(0), FRotation3::FromIdentity())), nullptr);
					EXPECT_EQ(WarningCapture.HitCount.load(), 1);
				}
			}
		};

		auto AddCrossParticleJoint = [&JointConstraints, &DynamicParticles]()
		{
			TVec2<TGeometryParticleHandle<FReal, 3>*> CrossParticleJoint = { DynamicParticles[0], DynamicParticles[1] };
			EXPECT_NE(JointConstraints.AddConstraint(CrossParticleJoint, FRigidTransform3(FVec3(0), FRotation3::FromIdentity())), nullptr);
		};

		if (bSelfReferencingFirst)
		{
			AddSelfReferencingJoints();
			AddCrossParticleJoint();
		}
		else
		{
			AddCrossParticleJoint();
			AddSelfReferencingJoints();
		}

		Evolution.AddConstraintContainer(JointConstraints);

		for (int32 TimeIndex = 0; TimeIndex < 10; ++TimeIndex)
		{
			Evolution.AdvanceOneTimeStep(0.1);
			Evolution.EndFrame(0.1);
		}

		// Only the joint between two distinct particles survived, and the container is left holding no
		// self-referencing constraint for AddConstraintsToGraph to hand to the island manager.
		EXPECT_EQ(JointConstraints.NumConstraints(), 1);
	}

	class JointSameParticleTest : public ::testing::TestWithParam<bool>
	{
	};

	TEST_P(JointSameParticleTest, AddConstraintRejected)
	{
		const bool bSelfReferencingFirst = GetParam();
		ChaosTest::JointSelfReferencingAddConstraint<FPBDRigidsEvolutionGBF>(bSelfReferencingFirst);

		SUCCEED();
	}

	INSTANTIATE_TEST_SUITE_P(SelfReferencingConstraints, JointSameParticleTest, ::testing::Bool());

	/**
	 * FPBDRigidsEvolutionGBF::CreateJointConstraint has to cope with AddConstraint refusing the
	 * constraint. It used to call SetSettings on the returned handle unconditionally, so a rejected
	 * self-referencing joint would dereference null right here rather than being reported.
	 *
	 * Both solver flavours are covered because CreateJointConstraint picks between two separate
	 * containers on bUseLinearSolver, and each one has its own AddConstraint.
	 */
	template<typename TEvolution>
	void JointSelfReferencingCreateConstraint(bool bUseLinearSolver)
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
		TEvolution Evolution(Particles, PhysicalMaterials);
		InitEvolutionSettings(Evolution);

		TArray<FPBDRigidParticleHandle*> DynamicParticles = Evolution.CreateDynamicParticles(2);
		for (FPBDRigidParticleHandle* Particle : DynamicParticles)
		{
			Evolution.EnableParticle(Particle);
		}

		FPBDJointSettings JointSettings;
		JointSettings.bUseLinearSolver = bUseLinearSolver;

		const FParticlePair SelfPair = { DynamicParticles[0], DynamicParticles[0] };
		{
			FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning,
				TEXT("Rejected joint constraint: both ends resolve to the same particle"));

			EXPECT_EQ(Evolution.CreateJointConstraint(SelfPair, JointSettings), nullptr);
			EXPECT_EQ(WarningCapture.HitCount.load(), 1);
		}

		const FParticlePair CrossPair = { DynamicParticles[0], DynamicParticles[1] };
		EXPECT_NE(Evolution.CreateJointConstraint(CrossPair, JointSettings), nullptr);

		for (int32 TimeIndex = 0; TimeIndex < 10; ++TimeIndex)
		{
			Evolution.AdvanceOneTimeStep(0.1);
			Evolution.EndFrame(0.1);
		}
	}

	class JointCreateConstraintTest : public ::testing::TestWithParam<bool>
	{
	};

	TEST_P(JointCreateConstraintTest, ReturnsNullHandle)
	{
		const bool bUseLinearSolver = GetParam();
		ChaosTest::JointSelfReferencingCreateConstraint<FPBDRigidsEvolutionGBF>(bUseLinearSolver);

		SUCCEED();
	}

	INSTANTIATE_TEST_SUITE_P(SelfReferencingConstraints, JointCreateConstraintTest, ::testing::Bool());

	namespace
	{
		constexpr FReal JointClusterUnionDt = 0.05;
		constexpr FReal JointClusterUnionBodyExtent = 50;

		void FlushSolver(FPBDRigidsSolver* Solver, int32 NumSteps = 2)
		{
			for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
			{
				Solver->AdvanceAndDispatch_External(JointClusterUnionDt);
				Solver->UpdateGameThreadStructures();
			}
		}

		/**
		 * FClusterUnionManager::HandleAddOperation silently drops any particle whose CastToClustered()
		 * is null, and a single-particle proxy only gets a clustered internal handle while this is
		 * enabled. It defaults to false, so without it the union forms empty and every body resolves to
		 * itself.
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

			bool IsValid() const
			{
				return CVar != nullptr;
			}

		private:
			IConsoleVariable* CVar;
			bool bPrevious;
		};

		FSingleParticlePhysicsProxy* CreateBodyProxy(FPBDRigidsSolver* Solver, const FVec3& Position)
		{
			FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
			auto& Particle = Proxy->GetGameThreadAPI();
			FImplicitObjectPtr Geometry = FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-JointClusterUnionBodyExtent), FVec3(JointClusterUnionBodyExtent)));
			Particle.SetGeometry(Geometry);
			Solver->RegisterObject(Proxy);
			Particle.SetGravityEnabled(false);
			Particle.SetX(Position);
			SetCubeInertiaTensor(Particle, /*Dimension=*/2 * JointClusterUnionBodyExtent, /*Mass=*/1);
			return Proxy;
		}

		FJointConstraint* CreateJoint(FPBDRigidsSolver* Solver, FSingleParticlePhysicsProxy* BodyA, FSingleParticlePhysicsProxy* BodyB)
		{
			FJointConstraint* Joint = new FJointConstraint();
			Joint->SetPhysicsBodies({ BodyA->GetPhysicsObject(), BodyB->GetPhysicsObject() });

			// InitializeOnPhysicsThread only creates the joint once the settings have been dirtied, so
			// the control case below would look like a rejection if this were left alone.
			Joint->SetJointTransforms({ FTransform::Identity, FTransform::Identity });

			Solver->RegisterObject(Joint);
			return Joint;
		}
	}

	/**
	 * Two distinct actors are welded into one cluster union and then jointed to each other. Both
	 * resolve, via GetRootParticle, onto the union's shared InternalCluster, so the joint would connect
	 * that particle to itself. This tests whether self-referencing joints are filtered out in 
	 * FJointConstraintPhysicsProxy::InitializeOnPhysicsThread.
	 */
	GTEST_TEST(SelfReferencingConstraints, JointClusterUnionRootCollapseRejected)
	{
		FPromoteSingleParticlesToClusterScope PromoteSingleParticlesToCluster;
		ASSERT_TRUE(PromoteSingleParticlesToCluster.IsValid());

		FChaosSolversModule* Module = FChaosSolversModule::GetModule();
		ASSERT_NE(Module, nullptr);

		FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/-1);
		ASSERT_NE(Solver, nullptr);

		FSingleParticlePhysicsProxy* BodyAProxy = CreateBodyProxy(Solver, FVec3(0, 0, 100));
		FSingleParticlePhysicsProxy* BodyBProxy = CreateBodyProxy(Solver, FVec3(100, 0, 100));
		FSingleParticlePhysicsProxy* UnmergedProxy = CreateBodyProxy(Solver, FVec3(0, 0, 0));
		FlushSolver(Solver);

		FClusterCreationParameters ClusterParameters;
		FClusterUnionInitData ClusterUnionInitData;
		ClusterUnionInitData.UserData = nullptr;
		ClusterUnionInitData.InitialTransform = FTransform::Identity;

		FClusterUnionPhysicsProxy* ClusterUnionProxy = new FClusterUnionPhysicsProxy(nullptr, ClusterParameters, ClusterUnionInitData);
		ClusterUnionProxy->Initialize_External();
		Solver->RegisterObject(ClusterUnionProxy);

		// AddPhysicsObjects_External enqueues a command that reads ClusterUnionIndex, which is only
		// assigned once Initialize_Internal has run.
		FlushSolver(Solver);

		ClusterUnionProxy->AddPhysicsObjects_External({ BodyAProxy->GetPhysicsObject(), BodyBProxy->GetPhysicsObject() });
		FlushSolver(Solver);

		// Confirm the fixture built the collapse before asserting on the guard: the two bodies are
		// distinct on the game thread but share one root particle.
		Solver->EnqueueCommandImmediate([ClusterUnionProxy, BodyAProxy, BodyBProxy]()
			{
				FGeometryParticleHandle* InternalCluster = ClusterUnionProxy->GetParticle_Internal();
				EXPECT_NE(InternalCluster, nullptr);
				EXPECT_NE(BodyAProxy->GetPhysicsObject(), BodyBProxy->GetPhysicsObject());
				EXPECT_EQ(BodyAProxy->GetPhysicsObject()->GetRootParticle<EThreadContext::Internal>(), InternalCluster);
				EXPECT_EQ(BodyBProxy->GetPhysicsObject()->GetRootParticle<EThreadContext::Internal>(), InternalCluster);
			});
		FlushSolver(Solver);

		FJointConstraint* CollapsedJoint = CreateJoint(Solver, BodyAProxy, BodyBProxy);
		{
			FCountedWarnFilterScope WarningCapture = FilterWarnings("LogChaos", ELogVerbosity::Warning, 
				TEXT("Skipped joint constraint proxy init: both bodies resolved to the same root particle"));

			FlushSolver(Solver);
			EXPECT_EQ(WarningCapture.HitCount.load(), 1);
		}

		FJointConstraintPhysicsProxy* CollapsedProxy = CollapsedJoint->GetProxy<FJointConstraintPhysicsProxy>();
		ASSERT_NE(CollapsedProxy, nullptr);
		EXPECT_EQ(CollapsedProxy->GetHandle(), nullptr);

		// Control case: a body outside the union still resolves to itself, so that joint is created.
		FJointConstraint* NormalJoint = CreateJoint(Solver, BodyAProxy, UnmergedProxy);
		FlushSolver(Solver);

		FJointConstraintPhysicsProxy* NormalProxy = NormalJoint->GetProxy<FJointConstraintPhysicsProxy>();
		ASSERT_NE(NormalProxy, nullptr);
		EXPECT_NE(NormalProxy->GetHandle(), nullptr);

		// A self-referencing joint that slipped through would reach the island graph on one of these
		// steps and trip the FPBDIslandManager::CreateGraphEdge ensure.
		FlushSolver(Solver, 10);

		Solver->UnregisterObject(NormalJoint);
		Solver->UnregisterObject(CollapsedJoint);
		Solver->UnregisterObject(ClusterUnionProxy);
		Solver->UnregisterObject(UnmergedProxy);
		Solver->UnregisterObject(BodyBProxy);
		Solver->UnregisterObject(BodyAProxy);
		FlushSolver(Solver);

		Module->DestroySolver(Solver);
	}
}
