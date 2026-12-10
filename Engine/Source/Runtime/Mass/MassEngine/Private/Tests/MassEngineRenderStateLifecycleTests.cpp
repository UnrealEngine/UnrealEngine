// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Light/MassEngineLightFragments.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassCreateRenderStateContext.h"
#include "MassRenderStateCreatedTagCommands.h"
#include "MassUpdateRenderStateContext.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderStateHelper.h"

#define UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT "System.Engine.Mass.MassEngine.RenderState.Lifecycle"

// The lifecycle rules FMassRenderStateHelper applies to every kind, driven through its entry points on a kind with no renderer behind it.
// World-free: a standalone entity manager holds the entities, no processor runs and the pass contexts have no scene to batch into.
namespace MassEngineRenderStateLifecycleTests
{

/**
 * A kind implementing the required operations only.
 * A test sets its gate, whether it holds render state and what its operations answer, then reads how often the rules called them.
 * Borrows the created tag of an engine kind, the primitive kinds' by default, so the tests need no reflected type of their own.
 */
struct FFakeRenderStateHelper : public FMassRenderStateHelper
{
	using Super = FMassRenderStateHelper;

	FFakeRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager)
		: Super(InEntityHandle, InEntityManager)
	{
	}

	//~ Begin FMassRenderStateHelper interface
	virtual bool ShouldCreateRenderState() const override
	{
		return bGateOpen;
	}

	virtual bool IsRenderStateCreated() const override
	{
		return bLive;
	}

	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform;
	}

	virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override
	{
		return CreatedTagType;
	}
	//~ End FMassRenderStateHelper interface

	const UScriptStruct* CreatedTagType = FMassSceneProxyCreatedTag::StaticStruct();
	bool bGateOpen = false;
	bool bLive = false;
	EMassRenderStateCreateResult CreateAnswer = EMassRenderStateCreateResult::Done;
	EMassRenderStateApplyResult ApplyAnswer = EMassRenderStateApplyResult::Applied;

	int32 NumCreateCalls = 0;
	int32 NumApplyCalls = 0;
	int32 NumReleaseCalls = 0;

protected:
	//~ Begin FMassRenderStateHelper interface
	virtual EMassRenderStateCreateResult CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context) override
	{
		++NumCreateCalls;
		bLive = CreateAnswer == EMassRenderStateCreateResult::Done;
		return CreateAnswer;
	}

	virtual EMassRenderStateApplyResult ApplyChangesInPlace(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override
	{
		++NumApplyCalls;
		return ApplyAnswer;
	}

	virtual void ReleaseRenderState(FMassDestroyRenderStateContext* Context) override
	{
		++NumReleaseCalls;
		bLive = false;
	}
	//~ End FMassRenderStateHelper interface
};

/** A kind that also implements the optional operations, as the primitive kinds do. */
struct FFakeGuardedRenderStateHelper final : public FFakeRenderStateHelper
{
	using Super = FFakeRenderStateHelper;

	FFakeGuardedRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager)
		: Super(InEntityHandle, InEntityManager)
	{
	}

	EMassRenderStatePreCreateResult PreCreateAnswer = EMassRenderStatePreCreateResult::Ready;
	bool bAllowInvalidate = true;

	int32 NumGatedOutCalls = 0;
	int32 NumPostInvalidateCalls = 0;
	/** What the after-hook found when it ran: the rule releases and issues the tag removal ahead of it. */
	bool bReleasedBeforePostInvalidate = false;
	bool bTagClearedBeforePostInvalidate = false;

protected:
	//~ Begin FMassRenderStateHelper interface
	virtual EMassRenderStatePreCreateResult PreCreateRenderState() override
	{
		return PreCreateAnswer;
	}

	virtual void OnCreateGatedOut() override
	{
		++NumGatedOutCalls;
	}

	virtual bool PreInvalidateRenderState() override
	{
		return bAllowInvalidate;
	}

	virtual void PostInvalidateRenderState() override
	{
		++NumPostInvalidateCalls;
		bReleasedBeforePostInvalidate = NumReleaseCalls > 0;
		bTagClearedBeforePostInvalidate = !FMassEntityView(GetEntityManager(), EntityHandle).HasTag<FMassSceneProxyCreatedTag>();
	}
	//~ End FMassRenderStateHelper interface
};

/** A standalone entity manager holding one entity that carries the created tag, as an entity does once its create pass is done. */
struct FLifecycleFixture
{
	FLifecycleFixture()
		: EntityManager(MakeShared<FMassEntityManager>())
	{
		EntityManager->SetDebugName(TEXT("MassEngineRenderStateLifecycleTests"));
		// No PostInitialize: the tests need no observer, and the observer manager wants an owner.
		FMassEntityManagerStorageInitParams InitializationParams;
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		EntityManager->Initialize(InitializationParams);

		const UScriptStruct* Composition[] =
			{
				FTransformFragment::StaticStruct(),
				FMassSceneProxyCreatedTag::StaticStruct(),
			};
		Entity = EntityManager->CreateEntity(EntityManager->CreateArchetype(Composition));
	}

	template<typename THelper>
	TSharedRef<THelper> MakeHelper() const
	{
		return MakeShared<THelper>(Entity, &EntityManager.Get());
	}

	bool HasCreatedTag() const
	{
		return FMassEntityView(*EntityManager, Entity).HasTag<FMassSceneProxyCreatedTag>();
	}

	TSharedRef<FMassEntityManager> EntityManager;
	FMassEntityHandle Entity;
};

} // namespace MassEngineRenderStateLifecycleTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleCreateGateClosedTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".CreateIsDoneWithoutAHandleWhenTheGateIsClosed"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleCreateGateClosedTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassCreateRenderStateContext CreateContext(*Fixture.EntityManager);

	// A kind without the optional operations.
	{
		const TSharedRef<FFakeRenderStateHelper> Helper = Fixture.MakeHelper<FFakeRenderStateHelper>();
		Helper->bGateOpen = false;

		TestTrue(TEXT("A closed gate is Done, so the entity is tagged and leaves the create query")
			, Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
		TestEqual(TEXT("The kind is not asked to create behind a closed gate"), Helper->NumCreateCalls, 0);
		TestFalse(TEXT("Nothing is held"), Helper->IsRenderStateCreated());
	}

	// A kind that wants to hear about the refusal.
	{
		const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
		Helper->bGateOpen = false;

		TestTrue(TEXT("A closed gate is Done for a kind with the optional operations too"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
		TestEqual(TEXT("The kind is not asked to create behind a closed gate"), Helper->NumCreateCalls, 0);
		TestEqual(TEXT("The kind is told the gate refused the creation"), Helper->NumGatedOutCalls, 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleCreateGateOpenTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".CreateCallsTheKindWhenTheGateIsOpen"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleCreateGateOpenTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassCreateRenderStateContext CreateContext(*Fixture.EntityManager);

	// The kind's answer is the pass's answer.
	{
		const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
		Helper->bGateOpen = true;
		Helper->CreateAnswer = EMassRenderStateCreateResult::Pending;

		TestTrue(TEXT("A kind that could not create yet keeps the entity in the create query")
			, Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Pending);
		TestEqual(TEXT("The kind was asked to create"), Helper->NumCreateCalls, 1);

		Helper->CreateAnswer = EMassRenderStateCreateResult::Done;
		TestTrue(TEXT("A kind that created is Done"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
		TestEqual(TEXT("The kind was asked again on the retry"), Helper->NumCreateCalls, 2);
		TestTrue(TEXT("The kind now holds render state"), Helper->IsRenderStateCreated());
		TestEqual(TEXT("An open gate is not reported as a refusal"), Helper->NumGatedOutCalls, 0);

		// Held render state answers before the gate and the kind.
		TestTrue(TEXT("Held render state is Done"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
		TestEqual(TEXT("The kind is not asked to create over held render state"), Helper->NumCreateCalls, 2);

		Helper->bGateOpen = false;
		TestTrue(TEXT("Held render state is Done behind a closed gate too"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
		TestEqual(TEXT("Held render state is not reported as a refusal"), Helper->NumGatedOutCalls, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleRebuildDroppedTest
	, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".RebuildRequestWithNothingLiveAndAClosedGateIsNotARebuild"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleRebuildDroppedTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassUpdateRenderStateContext UpdateContext(*Fixture.EntityManager);

	const TSharedRef<FFakeRenderStateHelper> Helper = Fixture.MakeHelper<FFakeRenderStateHelper>();
	Helper->bGateOpen = false;
	Helper->bLive = false;
	Helper->ApplyAnswer = EMassRenderStateApplyResult::RebuildProxy;

	TestTrue(TEXT("With nothing to destroy and nothing to create, a rebuild request is dropped")
		, Helper->ApplyChanges(EMassRenderStateChange::Transform, UpdateContext) == EMassRenderStateApplyResult::Applied);
	TestEqual(TEXT("The kind still took the change, so its state is current when the gate opens"), Helper->NumApplyCalls, 1);
	TestEqual(TEXT("Dropping the request releases nothing"), Helper->NumReleaseCalls, 0);
	TestTrue(TEXT("Dropping the request leaves the created tag alone"), Fixture.HasCreatedTag());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleRebuildKeptTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".RebuildRequestWithSomethingLiveIsARebuild"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleRebuildKeptTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassUpdateRenderStateContext UpdateContext(*Fixture.EntityManager);

	const TSharedRef<FFakeRenderStateHelper> Helper = Fixture.MakeHelper<FFakeRenderStateHelper>();
	Helper->ApplyAnswer = EMassRenderStateApplyResult::RebuildProxy;

	// Held render state must be destroyed, whatever the gate says about the next one.
	Helper->bLive = true;
	Helper->bGateOpen = false;
	TestTrue(TEXT("Held render state behind a closed gate is rebuilt, which destroys it")
		, Helper->ApplyChanges(EMassRenderStateChange::Transform, UpdateContext) == EMassRenderStateApplyResult::RebuildProxy);

	Helper->bGateOpen = true;
	TestTrue(TEXT("Held render state behind an open gate is rebuilt")
		, Helper->ApplyChanges(EMassRenderStateChange::Transform, UpdateContext) == EMassRenderStateApplyResult::RebuildProxy);

	// An open gate has something to create, so the entity must return to the create query.
	Helper->bLive = false;
	TestTrue(TEXT("An open gate with nothing held is rebuilt, which clears the created tag")
		, Helper->ApplyChanges(EMassRenderStateChange::Transform, UpdateContext) == EMassRenderStateApplyResult::RebuildProxy);

	// The rule only ever turns a rebuild into Applied, never the reverse.
	Helper->ApplyAnswer = EMassRenderStateApplyResult::Applied;
	Helper->bLive = true;
	TestTrue(TEXT("A change taken in place stays Applied")
		, Helper->ApplyChanges(EMassRenderStateChange::Transform, UpdateContext) == EMassRenderStateApplyResult::Applied);

	TestEqual(TEXT("The rule itself releases nothing: the dirty pass destroys on RebuildProxy"), Helper->NumReleaseCalls, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleInvalidateTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".InvalidateReleasesAndClearsTheCreatedTag"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleInvalidateTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	// With render state held.
	{
		const FLifecycleFixture Fixture;
		const TSharedRef<FFakeRenderStateHelper> Helper = Fixture.MakeHelper<FFakeRenderStateHelper>();
		Helper->bLive = true;
		UTEST_TRUE(TEXT("The entity starts with the created tag"), Fixture.HasCreatedTag());

		Helper->InvalidateRenderState(/*Context*/nullptr);

		TestEqual(TEXT("The render state is released"), Helper->NumReleaseCalls, 1);
		TestFalse(TEXT("Nothing is held afterwards"), Helper->IsRenderStateCreated());
		TestFalse(TEXT("The created tag is cleared, so the next create pass sees the entity"), Fixture.HasCreatedTag());
	}

	// With nothing held, on a kind without the optional guard: tagged without render state is how a kind that could not create ends a create pass.
	{
		const FLifecycleFixture Fixture;
		const TSharedRef<FFakeRenderStateHelper> Helper = Fixture.MakeHelper<FFakeRenderStateHelper>();
		Helper->bLive = false;

		Helper->InvalidateRenderState(/*Context*/nullptr);

		TestEqual(TEXT("The kind is asked to release even with nothing held"), Helper->NumReleaseCalls, 1);
		TestFalse(TEXT("The created tag is cleared with nothing held too"), Fixture.HasCreatedTag());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleDestroyTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".DestroyReleasesAndLeavesTheCreatedTag"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleDestroyTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
	Helper->bLive = true;
	// The guard does not apply to a destroy.
	Helper->bAllowInvalidate = false;

	Helper->DestroyRenderState(/*Context*/nullptr);

	TestEqual(TEXT("The render state is released"), Helper->NumReleaseCalls, 1);
	TestFalse(TEXT("Nothing is held afterwards"), Helper->IsRenderStateCreated());
	TestTrue(TEXT("The created tag is the caller's to clear"), Fixture.HasCreatedTag());
	TestEqual(TEXT("A destroy is not an invalidation"), Helper->NumPostInvalidateCalls, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecyclePreCreateTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".CreatePreCheckAnswersPassThrough"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecyclePreCreateTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassCreateRenderStateContext CreateContext(*Fixture.EntityManager);

	const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
	Helper->bGateOpen = true;

	Helper->PreCreateAnswer = EMassRenderStatePreCreateResult::Pending;
	TestTrue(TEXT("A pending pre-check keeps the entity in the create query"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Pending);
	TestEqual(TEXT("A pending pre-check stops ahead of the creation"), Helper->NumCreateCalls, 0);

	Helper->PreCreateAnswer = EMassRenderStatePreCreateResult::NothingToPresent;
	TestTrue(TEXT("Nothing to present destroys the entity"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::DestroyEntity);
	TestEqual(TEXT("Nothing to present stops ahead of the creation"), Helper->NumCreateCalls, 0);

	// Ahead of the gate and of held render state, so an entity with nothing to present is destroyed whatever its state.
	Helper->bGateOpen = false;
	TestTrue(TEXT("Nothing to present wins over a closed gate"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::DestroyEntity);
	TestEqual(TEXT("The gate was not consulted, so no refusal is reported"), Helper->NumGatedOutCalls, 0);

	Helper->bLive = true;
	TestTrue(TEXT("Nothing to present wins over held render state"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::DestroyEntity);

	Helper->bLive = false;
	Helper->bGateOpen = true;
	Helper->PreCreateAnswer = EMassRenderStatePreCreateResult::Ready;
	TestTrue(TEXT("A ready pre-check lets the creation through"), Helper->TryCreateRenderState(CreateContext) == EMassRenderStateCreateResult::Done);
	TestEqual(TEXT("The kind was asked to create"), Helper->NumCreateCalls, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleInvalidateVetoTest, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".InvalidateBeforeHookCanVeto"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleInvalidateVetoTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
	Helper->bLive = true;

	Helper->bAllowInvalidate = false;
	Helper->InvalidateRenderState(/*Context*/nullptr);

	TestEqual(TEXT("A refused invalidation releases nothing"), Helper->NumReleaseCalls, 0);
	TestTrue(TEXT("A refused invalidation keeps the render state"), Helper->IsRenderStateCreated());
	TestTrue(TEXT("A refused invalidation keeps the created tag"), Fixture.HasCreatedTag());
	TestEqual(TEXT("A refused invalidation skips the after-hook"), Helper->NumPostInvalidateCalls, 0);

	Helper->bAllowInvalidate = true;
	Helper->InvalidateRenderState(/*Context*/nullptr);

	TestEqual(TEXT("An accepted invalidation releases"), Helper->NumReleaseCalls, 1);
	TestFalse(TEXT("An accepted invalidation clears the created tag"), Fixture.HasCreatedTag());
	TestEqual(TEXT("The after-hook runs once"), Helper->NumPostInvalidateCalls, 1);
	TestTrue(TEXT("The after-hook runs after the release"), Helper->bReleasedBeforePostInvalidate);
	TestTrue(TEXT("The after-hook runs after the created tag is cleared"), Helper->bTagClearedBeforePostInvalidate);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleReleaseForRecreateTest
	, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".ReleaseForRecreateSkipsTheAfterHook"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleReleaseForRecreateTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
	Helper->bLive = true;

	Helper->bAllowInvalidate = false;
	TestFalse(TEXT("A refused release is reported"), Helper->ReleaseRenderStateForRecreate(/*Context*/nullptr));
	TestEqual(TEXT("A refused release releases nothing"), Helper->NumReleaseCalls, 0);
	TestTrue(TEXT("A refused release keeps the created tag"), Fixture.HasCreatedTag());

	Helper->bAllowInvalidate = true;
	TestTrue(TEXT("An accepted release is reported"), Helper->ReleaseRenderStateForRecreate(/*Context*/nullptr));
	TestEqual(TEXT("The render state is released"), Helper->NumReleaseCalls, 1);
	TestFalse(TEXT("Nothing is held afterwards"), Helper->IsRenderStateCreated());
	TestFalse(TEXT("The created tag is cleared, so the next create pass sees the entity"), Fixture.HasCreatedTag());
	TestEqual(TEXT("The after-hook is the invalidation's alone"), Helper->NumPostInvalidateCalls, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleInvalidateInProcessingTest
	, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".InvalidateInsideProcessingDefersTheTagRemoval"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleInvalidateInProcessingTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	const TSharedRef<FFakeGuardedRenderStateHelper> Helper = Fixture.MakeHelper<FFakeGuardedRenderStateHelper>();
	Helper->bLive = true;

	// Processors invalidate from inside a processing window, where the composition cannot change under the running queries.
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		Helper->InvalidateRenderState(/*Context*/nullptr);

		TestEqual(TEXT("The render state is released within the call"), Helper->NumReleaseCalls, 1);
		TestFalse(TEXT("Nothing is held afterwards"), Helper->IsRenderStateCreated());
		TestTrue(TEXT("The created tag stays until the commands are flushed"), Fixture.HasCreatedTag());
		TestEqual(TEXT("The after-hook runs within the call"), Helper->NumPostInvalidateCalls, 1);
		TestFalse(TEXT("The after-hook still sees the created tag"), Helper->bTagClearedBeforePostInvalidate);
	}

	Fixture.EntityManager->FlushCommands();
	TestFalse(TEXT("The flush clears the created tag, so the next create pass sees the entity"), Fixture.HasCreatedTag());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleInvalidateBatchTest
	, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".InvalidationsInOneProcessingWindowClearEachKindsOwnTag"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleInvalidateBatchTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;

	const FLifecycleFixture Fixture;
	FMassEntityManager& Manager = *Fixture.EntityManager;

	// Every entity carries the created tags of two kinds, so a removal landing on the wrong tag type shows.
	const UScriptStruct* Composition[] =
		{
			FTransformFragment::StaticStruct(),
			FMassSceneProxyCreatedTag::StaticStruct(),
			FMassLightSceneProxyCreatedTag::StaticStruct(),
		};
	const FMassArchetypeHandle Archetype = Manager.CreateArchetype(Composition);
	const FMassEntityHandle FirstMeshEntity = Manager.CreateEntity(Archetype);
	const FMassEntityHandle LightEntity = Manager.CreateEntity(Archetype);
	const FMassEntityHandle SecondMeshEntity = Manager.CreateEntity(Archetype);

	const auto MakeLiveHelper = [&Manager](const FMassEntityHandle Entity, const UScriptStruct* CreatedTagType)
	{
		const TSharedRef<FFakeRenderStateHelper> Helper = MakeShared<FFakeRenderStateHelper>(Entity, &Manager);
		Helper->CreatedTagType = CreatedTagType;
		Helper->bLive = true;
		return Helper;
	};
	const TSharedRef<FFakeRenderStateHelper> FirstMeshHelper = MakeLiveHelper(FirstMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());
	const TSharedRef<FFakeRenderStateHelper> LightHelper = MakeLiveHelper(LightEntity, FMassLightSceneProxyCreatedTag::StaticStruct());
	const TSharedRef<FFakeRenderStateHelper> SecondMeshHelper = MakeLiveHelper(SecondMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Manager.NewProcessingScope();
		FirstMeshHelper->InvalidateRenderState(/*Context*/nullptr);
		LightHelper->InvalidateRenderState(/*Context*/nullptr);
		SecondMeshHelper->InvalidateRenderState(/*Context*/nullptr);
	}
	Manager.FlushCommands();

	const FMassEntityView FirstMeshView(Manager, FirstMeshEntity);
	const FMassEntityView LightView(Manager, LightEntity);
	const FMassEntityView SecondMeshView(Manager, SecondMeshEntity);
	TestFalse(TEXT("The first mesh kind's tag is cleared"), FirstMeshView.HasTag<FMassSceneProxyCreatedTag>());
	TestTrue(TEXT("The first mesh entity keeps the light kind's tag"), FirstMeshView.HasTag<FMassLightSceneProxyCreatedTag>());
	TestFalse(TEXT("The light kind's tag is cleared"), LightView.HasTag<FMassLightSceneProxyCreatedTag>());
	TestTrue(TEXT("The light entity keeps the mesh kind's tag"), LightView.HasTag<FMassSceneProxyCreatedTag>());
	TestFalse(TEXT("The second mesh kind's tag is cleared"), SecondMeshView.HasTag<FMassSceneProxyCreatedTag>());
	TestTrue(TEXT("The second mesh entity keeps the light kind's tag"), SecondMeshView.HasTag<FMassLightSceneProxyCreatedTag>());

	// The manager rotates its command buffers and each reuses its removal command.
	// Enough windows follow to come back to the buffer of the first one, which must not replay its entities.
	constexpr int32 NumFollowingWindows = 4;
	for (int32 WindowIndex = 0; WindowIndex < NumFollowingWindows; ++WindowIndex)
	{
		Manager.AddTagToEntity(FirstMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());
		Manager.AddTagToEntity(SecondMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());
		SecondMeshHelper->bLive = true;
		{
			const FMassEntityManager::FScopedProcessing ProcessingScope = Manager.NewProcessingScope();
			SecondMeshHelper->InvalidateRenderState(/*Context*/nullptr);
		}
		Manager.FlushCommands();

		TestFalse(TEXT("A later window clears the tag of the entity it invalidated"), FMassEntityView(Manager, SecondMeshEntity).HasTag<FMassSceneProxyCreatedTag>());
		TestTrue(TEXT("A later window leaves an entity only the first one invalidated"), FMassEntityView(Manager, FirstMeshEntity).HasTag<FMassSceneProxyCreatedTag>());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineRenderStateLifecycleAddCreatedTagsTest
	, UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT ".CreatedTagAdditionsInOneProcessingWindowLandOnEachKindsOwnTag"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineRenderStateLifecycleAddCreatedTagsTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineRenderStateLifecycleTests;
	using UE::MassEngine::RenderState::Private::FMassCommandAddCreatedTags;

	const FLifecycleFixture Fixture;
	FMassEntityManager& Manager = *Fixture.EntityManager;

	// The create pass issues this command: no test world runs that pass, so the command is pushed directly.
	const UScriptStruct* Composition[] =
		{
			FTransformFragment::StaticStruct(),
		};
	const FMassArchetypeHandle Archetype = Manager.CreateArchetype(Composition);
	const FMassEntityHandle FirstMeshEntity = Manager.CreateEntity(Archetype);
	const FMassEntityHandle LightEntity = Manager.CreateEntity(Archetype);
	const FMassEntityHandle SecondMeshEntity = Manager.CreateEntity(Archetype);

	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Manager.NewProcessingScope();
		Manager.Defer().PushCommand<FMassCommandAddCreatedTags>(FirstMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());
		Manager.Defer().PushCommand<FMassCommandAddCreatedTags>(LightEntity, FMassLightSceneProxyCreatedTag::StaticStruct());
		Manager.Defer().PushCommand<FMassCommandAddCreatedTags>(SecondMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());

		TestFalse(TEXT("The tag waits for the flush"), FMassEntityView(Manager, FirstMeshEntity).HasTag<FMassSceneProxyCreatedTag>());
	}
	Manager.FlushCommands();

	const FMassEntityView FirstMeshView(Manager, FirstMeshEntity);
	const FMassEntityView LightView(Manager, LightEntity);
	const FMassEntityView SecondMeshView(Manager, SecondMeshEntity);
	TestTrue(TEXT("The first mesh entity gets the mesh kind's tag"), FirstMeshView.HasTag<FMassSceneProxyCreatedTag>());
	TestFalse(TEXT("The first mesh entity does not get the light kind's tag"), FirstMeshView.HasTag<FMassLightSceneProxyCreatedTag>());
	TestTrue(TEXT("The light entity gets the light kind's tag"), LightView.HasTag<FMassLightSceneProxyCreatedTag>());
	TestFalse(TEXT("The light entity does not get the mesh kind's tag"), LightView.HasTag<FMassSceneProxyCreatedTag>());
	TestTrue(TEXT("The second mesh entity gets the mesh kind's tag"), SecondMeshView.HasTag<FMassSceneProxyCreatedTag>());
	TestFalse(TEXT("The second mesh entity does not get the light kind's tag"), SecondMeshView.HasTag<FMassLightSceneProxyCreatedTag>());

	// The manager rotates its command buffers and each reuses its command.
	// Enough windows follow to come back to the buffer of the first one, which must not replay its entities.
	Manager.RemoveTagFromEntity(FirstMeshEntity, FMassSceneProxyCreatedTag::StaticStruct());
	constexpr int32 NumFollowingWindows = 4;
	for (int32 WindowIndex = 0; WindowIndex < NumFollowingWindows; ++WindowIndex)
	{
		const FMassEntityHandle LaterEntity = Manager.CreateEntity(Archetype);
		{
			const FMassEntityManager::FScopedProcessing ProcessingScope = Manager.NewProcessingScope();
			Manager.Defer().PushCommand<FMassCommandAddCreatedTags>(LaterEntity, FMassLightSceneProxyCreatedTag::StaticStruct());
		}
		Manager.FlushCommands();

		TestTrue(TEXT("A later window tags the entity it names"), FMassEntityView(Manager, LaterEntity).HasTag<FMassLightSceneProxyCreatedTag>());
		TestFalse(TEXT("A later window leaves an entity only the first one tagged"), FMassEntityView(Manager, FirstMeshEntity).HasTag<FMassSceneProxyCreatedTag>());
	}

	return true;
}

#undef UE_MASS_RENDER_STATE_LIFECYCLE_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
