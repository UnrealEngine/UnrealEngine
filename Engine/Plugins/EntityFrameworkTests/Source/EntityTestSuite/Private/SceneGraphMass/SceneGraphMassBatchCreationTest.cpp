// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphMassTestTypes.h"
#include "SceneGraphTestFixtures.h"
#include "SceneTypes.h"
#include "Tests/AutomationCommon.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// The BatchCreation scenarios cover the grouped builds collected by FScopedEntityCreationBatch, with RollbackRestoresPerEntityBuilds covering the SceneGraph.Mass.BatchEntityCreation rollback.
namespace SceneGraphMassTests::BatchCreation
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

//-----------------------------------------------------------------------------
// Batched creation: siblings added in one call share one grouped build, so the creation observers broadcast one entity collection instead of one per entity,
// and every entity still comes out fully initialized by the time the add returns.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationGroupingTest, TEST_NAME_ROOT ".BatchCreation.GroupsSiblingsIntoOneObserverPass", WorldTestFlags)
bool FSceneGraphMassBatchCreationGroupingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// Pin the batching path: an ambient rollback value would invert every grouped expectation below.
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("One batched creation broadcast covers all same-composition siblings"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The broadcast observed every sibling"), Counter->ObservedEntityCount, 3);

	for (verse::entity* Child : Children)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), View.IsValid());
		const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("Every sibling carries its initial transform fragment"), Fragment);
		UTEST_TRUE(TEXT("Every sibling's initial transform value is applied"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	}
	return true;
}

//-----------------------------------------------------------------------------
// Batched creation groups by shared fragment VALUES, not just composition: chunk selection takes one value set per batched call,
// so same-composition entities with different const shared values must split into separate grouped builds and still land their own values.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationSharedValueSplitTest, TEST_NAME_ROOT ".BatchCreation.SplitsByConstSharedValues", WorldTestFlags)
bool FSceneGraphMassBatchCreationSharedValueSplitTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	// First two children share a collision settings value, the third differs.
	FMassPhysicsCollisionSettingsFragment SharedSettings;
	SharedSettings.CollisionType = ECollisionEnabled::QueryOnly;
	UTEST_TRUE(TEXT("Queueing the shared value on the first child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[0], FInstancedStruct::Make(SharedSettings)));
	UTEST_TRUE(TEXT("Queueing the shared value on the second child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[1], FInstancedStruct::Make(SharedSettings)));

	FMassPhysicsCollisionSettingsFragment DivergentSettings;
	DivergentSettings.CollisionType = ECollisionEnabled::QueryAndPhysics;
	UTEST_TRUE(TEXT("Queueing the divergent value on the third child succeeds")
		, UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Children[2], FInstancedStruct::Make(DivergentSettings)));

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("The batch splits into one grouped build per shared value"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("The two broadcasts observed every sibling"), Counter->ObservedEntityCount, 3);

	const ECollisionEnabled::Type ExpectedTypes[3] = {ECollisionEnabled::QueryOnly, ECollisionEnabled::QueryOnly, ECollisionEnabled::QueryAndPhysics};
	for (int32 ChildIndex = 0; ChildIndex < 3; ++ChildIndex)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Children[ChildIndex]);
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), View.IsValid());
		const FMassPhysicsCollisionSettingsFragment* Settings = View.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
		UTEST_NOT_NULL(TEXT("Every sibling carries its collision settings const shared fragment"), Settings);
		UTEST_EQUAL(TEXT("Every sibling landed its own shared value"), Settings->CollisionType.GetValue(), ExpectedTypes[ChildIndex]);
	}
	return true;
}

//-----------------------------------------------------------------------------
// A queued creation destroyed before the flush must not leak its reserved handle: the flush detects the disowned entry and releases the reservation itself.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationCanceledTest, TEST_NAME_ROOT ".BatchCreation.DestroyBeforeFlushReleasesReservation", WorldTestFlags)
bool FSceneGraphMassBatchCreationCanceledTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The primed live entity keeps the baseline meaningful: DebugGetEntityCount reads -1 on untouched storage.
	if (!Fixture.CreateLiveChild(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

#if WITH_MASSENTITY_DEBUG
	const int32 BaselineEntityCount = Fixture.EntityManager->DebugGetEntityCount();
#endif // WITH_MASSENTITY_DEBUG

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;

		UTEST_TRUE(TEXT("Adding the entity inside an outer batch scope succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_FALSE(TEXT("The entity view is invalid while the batched build is queued"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

		UTEST_TRUE(TEXT("Removing the entity before the flush succeeds"), Child->RemoveFromParentNative());
	}

	Fixture.EntityManager->FlushCommands();

	UTEST_FALSE(TEXT("No Mass entity exists after the canceled batched build"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("The reserved handle was released (no leaked entity)"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount);
#endif // WITH_MASSENTITY_DEBUG
	return true;
}

//-----------------------------------------------------------------------------
// A batch flushed while Mass is processing defers as one create command carrying the whole batch, and the command flush still builds it grouped.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDuringProcessingTest, TEST_NAME_ROOT ".BatchCreation.DuringProcessingDefersWholeBatch", WorldTestFlags)
bool FSceneGraphMassBatchCreationDuringProcessingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	const FScopedBoolCVar EnableDeferral{TEXT("SceneGraph.Mass.DeferWhileProcessing"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave the deferred batch create outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();

		UTEST_TRUE(TEXT("Adding entities during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));
		UTEST_FALSE(TEXT("The first entity view is invalid while the batch is deferred"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
		UTEST_FALSE(TEXT("The second entity view is invalid while the batch is deferred"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
	}

	Fixture.EntityManager->FlushCommands();

	UTEST_EQUAL(TEXT("The command flush built the whole batch through one grouped broadcast"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The broadcast observed both entities"), Counter->ObservedEntityCount, 2);

	for (verse::entity* Child : Children)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("Every entity is built at the command flush"), View.IsValid());
		const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("Every entity carries its initial transform fragment"), Fragment);
		UTEST_TRUE(TEXT("Every entity's initial transform value is applied"), Fragment->GetTransform().Equals(Fixture.InitialTransform));
	}
	return true;
}

//-----------------------------------------------------------------------------
// Rollback: with SceneGraph.Mass.BatchEntityCreation off, the legacy per-entity builds are restored -
// one creation broadcast per entity, still fully initialized when the add returns.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationRollbackTest, TEST_NAME_ROOT ".BatchCreation.RollbackRestoresPerEntityBuilds", WorldTestFlags)
bool FSceneGraphMassBatchCreationRollbackTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar DisableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), false};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[3] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1] || !Children[2])
	{
		return false;
	}

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1], Children[2] }));

	UTEST_EQUAL(TEXT("The legacy path broadcasts once per entity"), Counter->ExecutionCount, 3);
	UTEST_EQUAL(TEXT("The broadcasts observed every sibling"), Counter->ObservedEntityCount, 3);

	for (verse::entity* Child : Children)
	{
		UTEST_TRUE(TEXT("Every sibling's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	}
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer contributing to a SIBLING of the same batched group hits the mutation window:
// the sibling's aggregator still reads BuildPending while its Mass entity is already built,
// so the contributions must land on the built entity through the finalize reconcile instead of being lost
// (fragment adds used to trip the archetype's FindChecked; const-shared adds used to strand silently).
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationSiblingMutationTest, TEST_NAME_ROOT ".BatchCreation.SiblingMutationReconciles", WorldTestFlags)
bool FSceneGraphMassBatchCreationSiblingMutationTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	UEntityMassSiblingMutationTestProcessor* Mutator = NewObject<UEntityMassSiblingMutationTestProcessor>();
	Mutator->SiblingToMutate = Children[1];
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Mutator);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Mutator);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	const FMassEntityView MutatedView = UE::SceneGraphAPI::Mass::GetEntityView(Children[1]);
	UTEST_TRUE(TEXT("The mutated sibling's Mass entity is built when the add returns"), MutatedView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = MutatedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The fragment contributed by the observer landed on the built entity"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	UTEST_TRUE(TEXT("The tag contributed by the observer landed"), MutatedView.HasTag<FMassRenderISMCandidateTag>());
	const FMassPhysicsCollisionSettingsFragment* Settings = MutatedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The const shared fragment contributed by the observer landed"), Settings);
	UTEST_EQUAL(TEXT("The const shared fragment carries the observer's value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	const FTransformFragment* MutatedTransform = MutatedView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The mutated sibling still carries its initial transform fragment"), MutatedTransform);
	UTEST_TRUE(TEXT("The mutated sibling's initial transform value is applied"), MutatedTransform->GetTransform().Equals(Fixture.InitialTransform));

	const FMassEntityView UntouchedView = UE::SceneGraphAPI::Mass::GetEntityView(Children[0]);
	UTEST_TRUE(TEXT("The untouched sibling's Mass entity is built"), UntouchedView.IsValid());
	UTEST_NULL(TEXT("The untouched sibling did not receive the observer's fragment"), UntouchedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>());
	return true;
}

//-----------------------------------------------------------------------------
// A parent and its owned child added in one scene-add operation share a composition, so they land in ONE grouped create.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationParentChildTest, TEST_NAME_ROOT ".BatchCreation.ParentChildShareOneGroup", WorldTestFlags)
bool FSceneGraphMassBatchCreationParentChildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Parent = Fixture.CreateContributingChild(*this);
	if (!Parent)
	{
		return false;
	}
	verse::entity* Child = Parent->CreateEntityNative<verse::entity>();
	UTEST_NOT_NULL(TEXT("Creating a child under the detached parent succeeds"), Child);
	Fixture.AddTransformContribution(Child);

	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the parent subtree outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Parent }));

	UTEST_TRUE(TEXT("The parent's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Parent).IsValid());
	UTEST_TRUE(TEXT("The child's Mass entity is built when the add returns"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	UTEST_EQUAL(TEXT("Parent and child were created through one grouped broadcast"), Counter->ExecutionCount, 1);
	UTEST_EQUAL(TEXT("The grouped broadcast covered both entities"), Counter->ObservedEntityCount, 2);
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer destroying group members from inside the creation broadcast exercises the
// destroyed-before-the-batched-call-returns window: the creation notification's context flushes the deferred
// destroys inside the batched create, so the finalize loop sees invalid handles and must consume the members
// without asserting or leaking reservations.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDestroyMidCreateTest, TEST_NAME_ROOT ".BatchCreation.ObserverDestroysMembersMidCreate", WorldTestFlags)
bool FSceneGraphMassBatchCreationDestroyMidCreateTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// The primed live entity keeps the baseline meaningful: DebugGetEntityCount reads -1 on untouched storage.
	if (!Fixture.CreateLiveChild(*this))
	{
		return false;
	}
#if WITH_MASSENTITY_DEBUG
	const int32 BaselineEntityCount = Fixture.EntityManager->DebugGetEntityCount();
#endif // WITH_MASSENTITY_DEBUG

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UEntityMassDestroyObservedTestProcessor* Destroyer = NewObject<UEntityMassDestroyObservedTestProcessor>();
	Destroyer->bArmed = true;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Destroyer);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Destroyer);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	UTEST_FALSE(TEXT("The first member's Mass entity is gone"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
	UTEST_FALSE(TEXT("The second member's Mass entity is gone"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
#if WITH_MASSENTITY_DEBUG
	UTEST_EQUAL(TEXT("The destroyed members leaked no entity or reservation"), Fixture.EntityManager->DebugGetEntityCount(), BaselineEntityCount);
#endif // WITH_MASSENTITY_DEBUG
	return true;
}

//-----------------------------------------------------------------------------
// An earlier group's creation observer contributing to a LATER group's member drifts that member's pending
// state from its group snapshot: the pre-build recheck detects it and the member rebuilds individually through
// the drifted-indices path, with the mutation (including a const-shared swap over its base value) applied.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftRebuildTest, TEST_NAME_ROOT ".BatchCreation.ObserverDriftsLaterGroupMember", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks, so A and B land in different groups and A's group builds first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));

	UEntityMassSiblingMutationTestProcessor* Mutator = NewObject<UEntityMassSiblingMutationTestProcessor>();
	Mutator->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Mutator);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Mutator);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding both entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB }));

	UTEST_EQUAL(TEXT("Both members were created through separate broadcasts"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("Both entities were created"), Counter->ObservedEntityCount, 2);

	const FMassEntityView DriftedView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The drifted member's Mass entity is built"), DriftedView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = DriftedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The mid-broadcast fragment contribution landed on the drifted member"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	const FMassPhysicsCollisionSettingsFragment* Settings = DriftedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The drifted member carries the const shared type"), Settings);
	UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value (latest wins)"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	return true;
}

//-----------------------------------------------------------------------------
// Drifted members that still share (composition, shared values) rebuild GROUPED, not serially:
// an earlier group's creation observers drift two later members identically, and the drifted set builds through one broadcast.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftRegroupTest, TEST_NAME_ROOT ".BatchCreation.DriftedSetRebuildsGrouped", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftRegroupTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B and C carry the same const-shared base value A lacks: they share a later group and A's group builds first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	verse::entity* EntityC = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB || !EntityC)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value to the second member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));
	UTEST_TRUE(TEXT("Contributing the base const shared value to the third member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityC, FInstancedStruct::Make(BaseCollision)));

	// One one-shot mutator per target: both fire during A's build and drift B and C identically.
	UEntityMassSiblingMutationTestProcessor* MutatorB = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorB->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorB);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorB);
	};
	UEntityMassSiblingMutationTestProcessor* MutatorC = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorC->SiblingToMutate = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorC);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorC);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the three entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB, EntityC }));

	UTEST_EQUAL(TEXT("The identically drifted members rebuilt through one broadcast: the first group, then the re-grouped drifted set"), Counter->ExecutionCount, 2);
	UTEST_EQUAL(TEXT("All three entities were created"), Counter->ObservedEntityCount, 3);
	for (verse::entity* Drifted : { EntityB, EntityC })
	{
		const FMassEntityView DriftedView = UE::SceneGraphAPI::Mass::GetEntityView(Drifted);
		UTEST_TRUE(TEXT("The drifted member's Mass entity is built"), DriftedView.IsValid());
		const FEntityMassSiblingMutationTestFragment* TestFragment = DriftedView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
		UTEST_NOT_NULL(TEXT("The mid-broadcast fragment contribution landed on the drifted member"), TestFragment);
		UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
		const FMassPhysicsCollisionSettingsFragment* Settings = DriftedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
		UTEST_NOT_NULL(TEXT("The drifted member carries the const shared type"), Settings);
		UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	}
	return true;
}

//-----------------------------------------------------------------------------
// A drifted rebuild's own observers can drift ANOTHER pending member, so drifted rebuilds cascade:
// A's build drifts B and C, B's rebuild strips C's interned const-shared type, and C still converges to a build without the stripped type.
// Exercises a third re-group round and the cross-round re-resolve + re-intern of pending state.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDriftCascadeTest, TEST_NAME_ROOT ".BatchCreation.DriftCascadeConverges", WorldTestFlags)
bool FSceneGraphMassBatchCreationDriftCascadeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks; C additionally carries the group-split fragment,
	// so the drifted rebuilds keep B and C in separate groups with B's building first.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	verse::entity* EntityC = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB || !EntityC)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::NoCollision;
	UTEST_TRUE(TEXT("Contributing the base const shared value to the second member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));
	UTEST_TRUE(TEXT("Contributing the base const shared value to the third member succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityC, FInstancedStruct::Make(BaseCollision)));
	const FEntityMassGroupSplitTestFragment SplitFragment;
	UE::SceneGraphAPI::Mass::AddFragmentInstance(EntityC, FConstStructView::Make(SplitFragment));

	UEntityMassSiblingMutationTestProcessor* MutatorB = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorB->SiblingToMutate = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorB);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorB);
	};
	UEntityMassSiblingMutationTestProcessor* MutatorC = NewObject<UEntityMassSiblingMutationTestProcessor>();
	MutatorC->SiblingToMutate = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(MutatorC);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(MutatorC);
	};
	// The strip triggers on the mutation fragment type, which first materializes on B's drifted rebuild:
	// it fires mid-cascade and drifts C a second time, off its already-rebuilt group snapshot.
	UEntityMassConstSharedStripTestProcessor* Stripper = NewObject<UEntityMassConstSharedStripTestProcessor>();
	Stripper->SetObservedFragmentType(*FEntityMassSiblingMutationTestFragment::StaticStruct());
	Stripper->SiblingToStrip = EntityC;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Stripper);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Stripper);
	};
	UEntityMassCreationCountingTestProcessor* Counter = NewObject<UEntityMassCreationCountingTestProcessor>();
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Counter);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Counter);
	};

	UTEST_TRUE(TEXT("Adding the three entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB, EntityC }));

	UTEST_EQUAL(TEXT("The cascade built through three broadcasts: A's group, B's rebuild, C's re-drifted rebuild"), Counter->ExecutionCount, 3);
	UTEST_EQUAL(TEXT("All three entities were created"), Counter->ObservedEntityCount, 3);
	const FMassEntityView CascadeView = UE::SceneGraphAPI::Mass::GetEntityView(EntityC);
	UTEST_TRUE(TEXT("The twice-drifted member's Mass entity is built"), CascadeView.IsValid());
	const FEntityMassSiblingMutationTestFragment* TestFragment = CascadeView.GetFragmentDataPtr<FEntityMassSiblingMutationTestFragment>();
	UTEST_NOT_NULL(TEXT("The first drift's fragment contribution landed"), TestFragment);
	UTEST_EQUAL(TEXT("The contributed fragment carries the observer's value"), TestFragment->Value, 42);
	UTEST_NULL(TEXT("The second drift's strip removed the const shared type"), CascadeView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	const FMassEntityView FirstRebuildView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The once-drifted member's Mass entity is built"), FirstRebuildView.IsValid());
	const FMassPhysicsCollisionSettingsFragment* Settings = FirstRebuildView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>();
	UTEST_NOT_NULL(TEXT("The once-drifted member keeps the const shared type"), Settings);
	UTEST_EQUAL(TEXT("The observer's const shared value replaced the base value"), Settings->CollisionType.GetValue(), ECollisionEnabled::QueryOnly);
	return true;
}

//-----------------------------------------------------------------------------
// Nested scopes are absorbed by the outermost: an inner scope closing flushes nothing, and the entity
// stays batch-pending until the outermost scope closes.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationNestedScopeTest, TEST_NAME_ROOT ".BatchCreation.NestedScopesFlushAtOutermost", WorldTestFlags)
bool FSceneGraphMassBatchCreationNestedScopeTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;
		{
			UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch InnerBatch;
			UTEST_TRUE(TEXT("Adding the child inside the nested scopes succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		}
		UTEST_FALSE(TEXT("The inner scope closing flushed nothing: the entity is still batch-pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	}
	UTEST_TRUE(TEXT("The outermost scope closing built the entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// A signal queued during initialize (AddInitializationSignal, accumulate phase) must survive the build's
// new-incarnation signal reset and deliver exactly once on the first build.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationInitSignalTest, TEST_NAME_ROOT ".BatchCreation.InitializeSignalDeliversOnFirstBuild", WorldTestFlags)
bool FSceneGraphMassBatchCreationInitSignalTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}
	const FName InitSignalName(TEXT("SceneGraphMassInitTestSignal"));
	UE::SceneGraphAPI::Mass::AddInitializationSignal(Child, InitSignalName);

	int32 DeliveryCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(InitSignalName).AddLambda(
		[&DeliveryCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			DeliveryCount += Entities.Num();
		});
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(InitSignalName).Remove(SignalHandle);
	};

	UTEST_TRUE(TEXT("Adding the child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_EQUAL(TEXT("The initialization signal delivered exactly once on the first build"), DeliveryCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer removing a group member from its parent mid-broadcast reenters full SceneGraph teardown
// while the member's build is mid-flight: the finalize loop must disown it (state reset by the teardown)
// without asserting, and the other member must finalize normally.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationDisownMidCreateTest, TEST_NAME_ROOT ".BatchCreation.ObserverRemovesMemberMidCreate", WorldTestFlags)
bool FSceneGraphMassBatchCreationDisownMidCreateTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Children[2] = {Fixture.CreateContributingChild(*this), Fixture.CreateContributingChild(*this)};
	if (!Children[0] || !Children[1])
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure:
	// flush whatever the early return leaves deferred before the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UEntityMassRemoveFromParentTestProcessor* Remover = NewObject<UEntityMassRemoveFromParentTestProcessor>();
	Remover->SiblingToRemove = Children[1];
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Remover);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Remover);
	};

	UTEST_TRUE(TEXT("Adding the siblings outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Children[0], Children[1] }));

	UTEST_TRUE(TEXT("The untouched member's Mass entity is built"), UE::SceneGraphAPI::Mass::GetEntityView(Children[0]).IsValid());
	UTEST_FALSE(TEXT("The removed member has no Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Children[1]).IsValid());
	return true;
}

//-----------------------------------------------------------------------------
// A creation observer removing an interned const-shared type from a not-yet-built member drives the accumulating
// removal's interned-strip branch; the member's group key no longer matches its snapshot, so it rebuilds
// individually without the type.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationInternedStripTest, TEST_NAME_ROOT ".BatchCreation.ObserverStripsInternedConstShared", WorldTestFlags)
bool FSceneGraphMassBatchCreationInternedStripTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// B carries a const-shared base value A lacks, so A's group builds first and the strip lands before B builds.
	verse::entity* EntityA = Fixture.CreateContributingChild(*this);
	verse::entity* EntityB = Fixture.CreateContributingChild(*this);
	if (!EntityA || !EntityB)
	{
		return false;
	}
	FMassPhysicsCollisionSettingsFragment BaseCollision;
	BaseCollision.CollisionType = ECollisionEnabled::QueryOnly;
	UTEST_TRUE(TEXT("Contributing the base const shared value succeeds"), UE::SceneGraphAPI::Mass::AddConstFragmentToShare(EntityB, FInstancedStruct::Make(BaseCollision)));

	UEntityMassConstSharedStripTestProcessor* Stripper = NewObject<UEntityMassConstSharedStripTestProcessor>();
	Stripper->SiblingToStrip = EntityB;
	Fixture.EntityManager->GetObserverManager().AddObserverInstance(Stripper);
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->GetObserverManager().RemoveObserverInstance(Stripper);
	};

	UTEST_TRUE(TEXT("Adding both entities outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ EntityA, EntityB }));

	const FMassEntityView StrippedView = UE::SceneGraphAPI::Mass::GetEntityView(EntityB);
	UTEST_TRUE(TEXT("The stripped member's Mass entity is built"), StrippedView.IsValid());
	UTEST_NULL(TEXT("The stripped const shared type did not reach the built entity"), StrippedView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>());
	const FTransformFragment* Transform = StrippedView.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The stripped member still carries its transform fragment"), Transform);
	UTEST_TRUE(TEXT("The stripped member's initial transform value is applied"), Transform->GetTransform().Equals(Fixture.InitialTransform));
	return true;
}

//-----------------------------------------------------------------------------
// One batch scope spanning adds in TWO worlds: the flush peels one world's entries per pass and builds each
// world's group against its own entity manager.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassBatchCreationMultiWorldTest, TEST_NAME_ROOT ".BatchCreation.MultiWorldFlushPeelsPerWorld", WorldTestFlags)
bool FSceneGraphMassBatchCreationMultiWorldTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	const FScopedBoolCVar EnableBatching{TEXT("SceneGraph.Mass.BatchEntityCreation"), true};
	FSceneGraphMassTestFixture FixtureA;
	FSceneGraphMassTestFixture FixtureB;
	if (!FixtureA.Initialize(*this) || !FixtureB.Initialize(*this))
	{
		return false;
	}

	verse::entity* ChildA = FixtureA.CreateContributingChild(*this);
	verse::entity* ChildB = FixtureB.CreateContributingChild(*this);
	if (!ChildA || !ChildB)
	{
		return false;
	}

	{
		UE::SceneGraphAPI::Mass::FScopedEntityCreationBatch OuterBatch;
		UTEST_TRUE(TEXT("Adding the first world's child succeeds"), FixtureA.RootEntity->AddEntitiesNative({ ChildA }));
		UTEST_TRUE(TEXT("Adding the second world's child succeeds"), FixtureB.RootEntity->AddEntitiesNative({ ChildB }));
		UTEST_FALSE(TEXT("The first world's child is still batch-pending inside the scope"), UE::SceneGraphAPI::Mass::GetEntityView(ChildA).IsValid());
		UTEST_FALSE(TEXT("The second world's child is still batch-pending inside the scope"), UE::SceneGraphAPI::Mass::GetEntityView(ChildB).IsValid());
	}

	UTEST_TRUE(TEXT("The first world's child built at the outermost scope close"), UE::SceneGraphAPI::Mass::GetEntityView(ChildA).IsValid());
	UTEST_TRUE(TEXT("The second world's child built at the outermost scope close"), UE::SceneGraphAPI::Mass::GetEntityView(ChildB).IsValid());
	return true;
}

} // namespace SceneGraphMassTests::BatchCreation

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
