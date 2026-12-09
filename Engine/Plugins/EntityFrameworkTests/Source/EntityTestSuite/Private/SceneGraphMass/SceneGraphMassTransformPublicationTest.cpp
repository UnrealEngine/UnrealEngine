// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionManager.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Misc/ScopeExit.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "SceneGraphTestFixtures.h"
#include "SceneTypes.h"
#include "Tests/AutomationCommon.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass"

// The TransformPublication scenarios cover the other deferral: marking an entity dirty and publishing its FTransformFragment are separate steps,
// with LegacyPathPublishesInline covering the SceneGraph.Mass.DeferTransformPublication rollback.
namespace SceneGraphMassTests::TransformPublication
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

//-----------------------------------------------------------------------------
// A mark writes nothing by itself: the flush publishes the latest value per entity and signals once,
// so repeated marks between two flushes collapse to a single write and a single signal.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformBatchedFlushTest, TEST_NAME_ROOT ".TransformPublication.BatchedFlush", WorldTestFlags)
bool FSceneGraphMassTransformBatchedFlushTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	// Pin the batching path: the legacy rollback publishes inside MarkTransformDirty, which would invert every expectation below.
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// Broadcasts and entities are counted separately: a regression to per-entity signalling keeps the entity total
	// but multiplies the broadcast count, which a single-entity test could not tell apart.
	int32 TransformBroadcastCount = 0;
	int32 TransformSignalCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformBroadcastCount, &TransformSignalCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++TransformBroadcastCount;
			TransformSignalCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	verse::entity* SecondChild = Fixture.CreateLiveChild(*this);
	if (!SecondChild)
	{
		return false;
	}

	const FTransform IntermediateTransform{FQuat::Identity, FVector(700.0, 800.0, 900.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, IntermediateTransform);
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	UE::SceneGraphAPI::Mass::MarkTransformDirty(SecondChild, Fixture.UpdatedTransform);

	const FTransformFragment* FragmentBeforeFlush = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present before the flush"), FragmentBeforeFlush);
	UTEST_TRUE(TEXT("Marking leaves the fragment untouched until the flush"), FragmentBeforeFlush->GetTransform().Equals(Fixture.InitialTransform));
	UTEST_EQUAL(TEXT("No TransformChanged signal is raised before the flush"), TransformSignalCount, 0);

	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the flush"), Fragment);
	UTEST_TRUE(TEXT("The flush publishes the latest marked transform, discarding the intermediate one"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));

	const FTransformFragment* SecondFragment = UE::SceneGraphAPI::Mass::GetEntityView(SecondChild).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The second entity has a transform fragment after the flush"), SecondFragment);
	UTEST_TRUE(TEXT("The flush publishes both entities"), SecondFragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("Repeated marks between two flushes coalesce, so each entity is signaled once"), TransformSignalCount, 2);
	UTEST_EQUAL(TEXT("Both entities are delivered in one batched broadcast per world"), TransformBroadcastCount, 1);

	// The flush must consume the queue: a second flush with nothing marked publishes nothing and signals nobody.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("A flush with no pending mark raises no broadcast"), TransformBroadcastCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// Under mass.FullyParallel the Mass processing window overlaps every publication pass, so an overlapped flush cannot wait for a non-processing pass:
// it consumes the queue into a deferred command that lands at the manager's own command flush.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformFlushDuringProcessingTest, TEST_NAME_ROOT ".TransformPublication.FlushDuringProcessingDefers", WorldTestFlags)
bool FSceneGraphMassTransformFlushDuringProcessingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	int32 TransformSignalCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformSignalCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			TransformSignalCount += Entities.Num();
		});

	// The delegate captures the stack-local counter by reference and the subsystem outlives this scope: unbind on every return path.
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	// UTEST_* inside the scope below returns early on failure, which would leave the deferred publication outstanding while the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

		const FTransformFragment* PendingFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("The transform fragment is present"), PendingFragment);
		UTEST_TRUE(TEXT("The overlapped flush defers the write instead of racing the processors"), PendingFragment->GetTransform().Equals(Fixture.InitialTransform));
		UTEST_EQUAL(TEXT("No signal is raised while the write is deferred"), TransformSignalCount, 0);
	}
	Fixture.EntityManager->FlushCommands();

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the command flush"), Fragment);
	UTEST_TRUE(TEXT("The deferred publication lands at the command flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The entity is signaled once by the deferred publication"), TransformSignalCount, 1);

	// The overlapped flush must still consume the queue: a later non-overlapped flush finds nothing to republish.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("The queue was consumed by the overlapped flush"), TransformSignalCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// Destroying a marked entity must leave nothing behind that blocks the next incarnation from publishing.
// Removing from the parent also uninitializes, which resets the Mass state, so this does not cover a dirty flag leaking across the destroy.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformRepublishAfterRebuildTest, TEST_NAME_ROOT ".TransformPublication.RepublishesAfterRebuild", WorldTestFlags)
bool FSceneGraphMassTransformRepublishAfterRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// The removal below defers a DestroyEntity command; flush it on every exit path rather than leaving it outstanding while the fixture tears the world down.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	// Mark, then take the entity out of the scene before the flush ever runs.
	// The destroy is deferred and no command flush happens here, so the Mass entity still exists; what the flush meets is an entry whose owning state was reset.
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	UTEST_TRUE(TEXT("Removing a marked entity from the scene succeeds"), Child->RemoveFromParentNative());

	// Drains the stale entry; the sibling RepublishesAfterMassRebuild test asserts the no-write behavior with a broadcast counter.
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	Fixture.AddTransformContribution(Child);
	UTEST_TRUE(TEXT("Re-adding the entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	UTEST_TRUE(TEXT("The rebuilt entity has a valid Mass entity"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	const FTransform RebuiltTransform{FQuat::Identity, FVector(1100.0, 1200.0, 1300.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, RebuiltTransform);
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt entity has a transform fragment"), Fragment);
	UTEST_TRUE(TEXT("The rebuilt entity publishes transforms again"), Fragment->GetTransform().Equals(RebuiltTransform));
	return true;
}

//-----------------------------------------------------------------------------
// Destroying the Mass entity leaves the aggregator state alive, and EnsureMassEntityCreated builds a new one from it.
// The dirty flag must not survive that transition: the flush skips a stale entry without clearing it, so a leaked flag blocks every later re-queue.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformRepublishAfterMassRebuildTest, TEST_NAME_ROOT ".TransformPublication.RepublishesAfterMassRebuild", WorldTestFlags)
bool FSceneGraphMassTransformRepublishAfterMassRebuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	// The destroy below defers a Mass command; flush it on every exit path.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	UE::SceneGraphAPI::Mass::DestroyMassEntity(Child);
	UTEST_FALSE(TEXT("The entity view no longer resolves after the destroy"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	// The destroy is deferred; run it now so the rebuild below does not leave it outstanding against a second Mass entity.
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("The aggregator state outlives the Mass entity"), UE::SceneGraphAPI::Mass::HasMassState(Child));

	// Flushing between the destroy and the rebuild drops the entry queued against the dead handle.
	int32 StaleBroadcastCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle StaleSignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&StaleBroadcastCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++StaleBroadcastCount;
		});
	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(StaleSignalHandle);
	};

	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());
	UTEST_EQUAL(TEXT("The stale entry publishes nothing and signals nobody"), StaleBroadcastCount, 0);

	UE::SceneGraphAPI::Mass::EnsureMassEntityCreated(Child);
	UTEST_TRUE(TEXT("A new Mass entity is built from the surviving state"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	const FTransform RebuiltTransform{FQuat::Identity, FVector(1400.0, 1500.0, 1600.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, RebuiltTransform);
	UE::SceneGraphAPI::Mass::FlushDirtyTransforms(Fixture.WorldWrapper.GetTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The rebuilt Mass entity has a transform fragment"), Fragment);
	UTEST_TRUE(TEXT("The rebuilt Mass entity publishes transforms again"), Fragment->GetTransform().Equals(RebuiltTransform));
	return true;
}

//-----------------------------------------------------------------------------
// The rollback path publishes inline instead of queueing, so the fragment and the signal land without any flush.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformLegacyPathTest, TEST_NAME_ROOT ".TransformPublication.LegacyPathPublishesInline", WorldTestFlags)
bool FSceneGraphMassTransformLegacyPathTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar DisableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), false};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	int32 TransformBroadcastCount = 0;
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);
	const FDelegateHandle SignalHandle = SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).AddLambda(
		[&TransformBroadcastCount](FName SignalName, TConstArrayView<FMassEntityHandle> Entities)
		{
			++TransformBroadcastCount;
		});

	ON_SCOPE_EXIT
	{
		SignalSubsystem->GetSignalDelegateByName(UE::Mass::Signals::TransformChanged).Remove(SignalHandle);
	};

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present"), Fragment);
	UTEST_TRUE(TEXT("The legacy path writes the fragment without waiting for a flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	UTEST_EQUAL(TEXT("The legacy path signals per mark, inline"), TransformBroadcastCount, 1);
	return true;
}

//-----------------------------------------------------------------------------
// The production wiring: marks queue for the world's publication node (registered in the PrePhysics execution phase at world initialization),
// which the world tick runs; the manager's Execute pass alone must not publish.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformFlushesFromWorldPhaseTest, TEST_NAME_ROOT ".TransformPublication.FlushesFromWorldPhase", WorldTestFlags)
bool FSceneGraphMassTransformFlushesFromWorldPhaseTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);

	const FTransformFragment* FragmentBeforeExecute = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present before the execute"), FragmentBeforeExecute);
	UTEST_TRUE(TEXT("Marking leaves the fragment untouched until the flush"), FragmentBeforeExecute->GetTransform().Equals(Fixture.InitialTransform));

	// Finishes registering the publication node created at world initialization, and pins the wiring:
	// the manager's Execute pass alone must not publish - publication belongs to the world's phase.
	FExecutionManager::Get().Execute();

	const FTransformFragment* FragmentAfterExecute = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the execute"), FragmentAfterExecute);
	UTEST_TRUE(TEXT("The Execute pass alone no longer publishes"), FragmentAfterExecute->GetTransform().Equals(Fixture.InitialTransform));

	// The world tick runs the TG_PrePhysics tick function that continues the PrePhysics execution phase, which runs the publication node.
	UTEST_TRUE(TEXT("The test world ticks"), Fixture.WorldWrapper.TickTestWorld());

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the world tick"), Fragment);
	UTEST_TRUE(TEXT("The world's PrePhysics phase publishes the pending transform"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));

	// Steady state: a later mark must republish on a later phase pass with no re-arming in between -
	// the publication node is unconditional precisely because a signaled node consumed its one signal and never ran again.
	const FTransform SecondTransform{FQuat::Identity, FVector(700.0, 800.0, 900.0)};
	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, SecondTransform);
	// Production runs Execute (OnBeginFrame) before every world tick; doing the same here also recovers the phase graph if the previous tick left it suspended mid-chain.
	FExecutionManager::Get().Execute();
	// FTickTaskManager only re-queues tick functions once GFrameCounter advances, and TickTestWorld only increments it after BeginPlay - advance manually.
	// Not restored: rolling the monotonic counter back would make already-visited tick functions skip a frame.
	GFrameCounter++;
	UTEST_TRUE(TEXT("The test world ticks a second frame"), Fixture.WorldWrapper.TickTestWorld());

	const FTransformFragment* SecondFragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the second world tick"), SecondFragment);
	UTEST_TRUE(TEXT("A second mark republishes on a later phase pass"), SecondFragment->GetTransform().Equals(SecondTransform));
	return true;
}

//-----------------------------------------------------------------------------
// A mark on a reserved-but-unbuilt entity cannot be queued, so it must reach the pending composition instead:
// initialization values are add-if-absent, so dropping it would publish the transform captured at initialization indefinitely.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformMarkDuringPendingBuildTest, TEST_NAME_ROOT ".TransformPublication.MarkDuringPendingBuild", WorldTestFlags)
bool FSceneGraphMassTransformMarkDuringPendingBuildTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateContributingChild(*this);
	if (!Child)
	{
		return false;
	}

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		UTEST_TRUE(TEXT("Adding an entity during Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
		UTEST_FALSE(TEXT("The entity view is invalid while the build is pending"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

		UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	}
	Fixture.EntityManager->FlushCommands();

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The Mass entity is built at the command flush"), View.IsValid());
	const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the deferred build"), Fragment);
	UTEST_TRUE(TEXT("The deferred build publishes the transform marked while it was pending, not the one captured at initialization")
		, Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	return true;
}

//-----------------------------------------------------------------------------
// The publication node's overlap handling, driven through a real world tick:
// a pass that overlaps Mass processing consumes the queue into a deferred command landing at the manager's command flush, instead of racing the processors with direct writes.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassTransformDefersWhileProcessingTest, TEST_NAME_ROOT ".TransformPublication.DefersWhileMassProcessing", WorldTestFlags)
bool FSceneGraphMassTransformDefersWhileProcessingTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	const FScopedBoolCVar EnableDeferredPublication{TEXT("SceneGraph.Mass.DeferTransformPublication"), true};

	verse::entity* Child = Fixture.CreateLiveChild(*this);
	if (!Child)
	{
		return false;
	}

	UE::SceneGraphAPI::Mass::MarkTransformDirty(Child, Fixture.UpdatedTransform);
	FExecutionManager::Get().Execute();

	// UTEST_* inside the scope below returns early from RunTest on failure,
	// which would skip the flush and leave deferred commands outstanding while the fixture tears the world down; runs before the fixture is destroyed.
	ON_SCOPE_EXIT
	{
		Fixture.EntityManager->FlushCommands();
	};

	{
		// Holds IsProcessing across the world tick, so the publication node's pass overlaps Mass processing.
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		GFrameCounter++;
		UTEST_TRUE(TEXT("The test world ticks while Mass is processing"), Fixture.WorldWrapper.TickTestWorld());

		const FTransformFragment* FragmentDuring = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
		UTEST_NOT_NULL(TEXT("The transform fragment is present during processing"), FragmentDuring);
		UTEST_TRUE(TEXT("The overlapped pass leaves the fragment for the command flush instead of racing the processors"), FragmentDuring->GetTransform().Equals(Fixture.InitialTransform));
	}

	// The overlapped pass consumed the queue into a deferred command; the manager's command flush lands the publication.
	Fixture.EntityManager->FlushCommands();

	const FTransformFragment* Fragment = UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FTransformFragment>();
	UTEST_NOT_NULL(TEXT("The transform fragment is present after the command flush"), Fragment);
	UTEST_TRUE(TEXT("The publication deferred by the overlapped pass lands at the command flush"), Fragment->GetTransform().Equals(Fixture.UpdatedTransform));
	return true;
}

} // namespace SceneGraphMassTests::TransformPublication

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
