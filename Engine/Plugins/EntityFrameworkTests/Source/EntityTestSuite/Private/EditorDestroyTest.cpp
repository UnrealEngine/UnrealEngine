// Copyright Epic Games, Inc. All Rights Reserved.
#include "EditorDestroyTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Editor.h"
#include "Entity.h"
#include "EntityReferenceCleanup.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"

BEGIN_DEFINE_SPEC(FEditorDestroyReferenceEliminationTest,
	"SceneGraph.EditorDestroy.ReferenceElimination",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
	UWorld* World = nullptr;
END_DEFINE_SPEC(FEditorDestroyReferenceEliminationTest)

void FEditorDestroyReferenceEliminationTest::Define()
{
	BeforeEach([this]()
	{
		TestContext = new FEntityTestHelpers::FEntityTestContext();
		World = TestContext->TestWorld;
	});

	AfterEach([this]()
	{
		// Flush all undo/redo entries before the world is destroyed.  Undo/redo tests leave
		// transactions on the stack that reference objects in TestWorld; if those entries are
		// not cleared first, BeginTransaction in the next test walks stale object pointers and
		// crashes.
		GEditor->ResetTransaction(FText::FromString(TEXT("EditorDestroyTest teardown")));
		delete TestContext;
		TestContext = nullptr;
		World = nullptr;
	});

	It("Clear reference", [this]()
	{
		// RF_Transactional is required: FClearDestroyedEntityRefs only nulls
		// references held by transactional objects so that undo can restore them.
		// Non-transactional objects are left for the GC to clean up.
		verse::entity* EntityB = NewObject<verse::entity>(World, NAME_None, RF_Transactional);
		UEntityReferenceHolder* Holder = NewObject<UEntityReferenceHolder>(World, NAME_None, RF_Transactional);
		Holder->ReferencedEntity = EntityB;

		ENTITY_TEST_TRUE("reference is set before destruction", Holder->ReferencedEntity == EntityB);

		{
			// The reference sweep runs when the cleanup batch goes out of scope.
			UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
			EntityB->EditorDestroy(ReferenceCleanup);
		}

		ENTITY_TEST_NULL("reference should be null after EditorDestroy", Holder->ReferencedEntity);
	});

	It("Undo clear reference", [this]()
	{
		// RF_Transactional is required for two reasons: FClearDestroyedEntityRefs
		// only nulls references in transactional objects, and Modify() only writes to the
		// undo buffer when RF_Transactional is set (SaveToTransactionBuffer no-ops without it).
		verse::entity* EntityB = NewObject<verse::entity>(World, NAME_None, RF_Transactional);
		UEntityReferenceHolder* Holder = NewObject<UEntityReferenceHolder>(World, NAME_None, RF_Transactional);
		Holder->ReferencedEntity = EntityB;

		GEditor->BeginTransaction(FText::FromString(TEXT("TestEditorDestroy")));
		{
			UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
			EntityB->EditorDestroy(ReferenceCleanup);
		}
		GEditor->EndTransaction();

		ENTITY_TEST_NULL("reference is null after EditorDestroy", Holder->ReferencedEntity);

		GEditor->UndoTransaction();

		ENTITY_TEST_NOT_NULL("reference is restored after undo",Holder->ReferencedEntity.Get());
		ENTITY_TEST_TRUE("reference points back to original entity after undo",	Holder->ReferencedEntity == EntityB);
	});

	It("Redo clear reference", [this]()
	{
		verse::entity* EntityB = NewObject<verse::entity>(World, NAME_None, RF_Transactional);
		UEntityReferenceHolder* Holder = NewObject<UEntityReferenceHolder>(World, NAME_None, RF_Transactional);
		Holder->ReferencedEntity = EntityB;

		GEditor->BeginTransaction(FText::FromString(TEXT("TestEditorDestroy")));
		{
			UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
			EntityB->EditorDestroy(ReferenceCleanup);
		}
		GEditor->EndTransaction();

		GEditor->UndoTransaction();
		ENTITY_TEST_TRUE("reference restored after undo", Holder->ReferencedEntity == EntityB);

		GEditor->RedoTransaction();
		ENTITY_TEST_NULL("reference re-nulled after redo", Holder->ReferencedEntity);
	});

	It("Batched clear reference", [this]()
	{
		// Destroy two entities through a single shared cleanup batch. Each EditorDestroy only accumulates
		// its garbage objects; the one ClearDestroyedEntityReferences pass runs when the batch goes out of
		// scope. This exercises the batched/deferred path used when deleting multiple entities at once.
		// RF_Transactional is required so the referencing holders are eligible for reference clearing.
		verse::entity* EntityA = NewObject<verse::entity>(World, NAME_None, RF_Transactional);
		verse::entity* EntityB = NewObject<verse::entity>(World, NAME_None, RF_Transactional);
		UEntityReferenceHolder* HolderA = NewObject<UEntityReferenceHolder>(World, NAME_None, RF_Transactional);
		UEntityReferenceHolder* HolderB = NewObject<UEntityReferenceHolder>(World, NAME_None, RF_Transactional);
		HolderA->ReferencedEntity = EntityA;
		HolderB->ReferencedEntity = EntityB;

		{
			UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
			EntityA->EditorDestroy(ReferenceCleanup);
			EntityB->EditorDestroy(ReferenceCleanup);

			// Still inside the batch: the single deferred sweep has not run yet, so references survive.
			ENTITY_TEST_TRUE("reference A still set before batch sweep", HolderA->ReferencedEntity == EntityA);
			ENTITY_TEST_TRUE("reference B still set before batch sweep", HolderB->ReferencedEntity == EntityB);
		}

		// The batch went out of scope: a single pass nulled both references.
		ENTITY_TEST_NULL("reference A nulled after batch sweep", HolderA->ReferencedEntity);
		ENTITY_TEST_NULL("reference B nulled after batch sweep", HolderB->ReferencedEntity);
	});
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
