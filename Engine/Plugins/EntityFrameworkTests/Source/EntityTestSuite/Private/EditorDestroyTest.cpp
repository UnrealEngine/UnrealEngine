// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "EditorDestroyTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Editor.h"
#include "Entity.h"
#include "EntityReferenceCleanup.h"
#include "EntityTestUtils.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "SceneGraphUtil.h"

BEGIN_DEFINE_SPEC(FEditorDestroyReferenceEliminationTest,
	"SceneGraph.EditorDestroy.ReferenceElimination",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
	UWorld* World = nullptr;
	verse::entity* LevelRoot = nullptr;
	bool bStoreInExternalPackages = false;

	verse::entity* CreateEntity(const TCHAR* Name)
	{
		UE::SceneGraphUtil::FCreateEntityParams Params(World, verse::entity::StaticClass());
		Params.EntityName = Name;
		Params.ParentEntity = LevelRoot;
		return UE::SceneGraphUtil::CreateEntity(Params);
	}

	// The holder sits inside an entity of its own, so in the external-package world it lives in that entity's file, like
	// a component referencing a sibling would
	UEntityReferenceHolder* CreateHolder(const TCHAR* Name)
	{
		return NewObject<UEntityReferenceHolder>(CreateEntity(Name), NAME_None, RF_Transactional);
	}

	void Destroy(verse::entity* Entity, UE::SceneGraphAPI::FScopedEntityReferenceCleanup& ReferenceCleanup)
	{
		ALevelEntity::GetLevelEntityActorChecked(Entity)->DestroyEntity(Entity, nullptr, false, &ReferenceCleanup);
	}
END_DEFINE_SPEC(FEditorDestroyReferenceEliminationTest)

void FEditorDestroyReferenceEliminationTest::Define()
{
	// Every case runs in a level that keeps its entities inline and in a level whose root stores its entities as external
	// files: the referencer and the destroyed entity then live in different packages, which the reference sweep has to
	// see through
	Describe({ "Inline", "ExternalPackages" }, [this](int32 Iteration)
	{
		BeforeEach([this, Iteration]()
		{
			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			LevelRoot = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->GetLevelEntity();
			bStoreInExternalPackages = Iteration == 1;
			if (bStoreInExternalPackages)
			{
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(LevelRoot, true);
			}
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
			LevelRoot = nullptr;
		});

		It("Clear reference", [this]()
		{
			// RF_Transactional is required: FClearDestroyedEntityRefs only nulls
			// references held by transactional objects so that undo can restore them.
			// Non-transactional objects are left for the GC to clean up.
			verse::entity* EntityB = CreateEntity(TEXT("EntityB"));
			UEntityReferenceHolder* Holder = CreateHolder(TEXT("Holder"));
			Holder->ReferencedEntity = EntityB;

			ENTITY_TEST_TRUE("reference is set before destruction", Holder->ReferencedEntity == EntityB);
			ENTITY_TEST_TRUE("the destroyed entity is stored the way the iteration says", EntityB->IsPackageExternal() == bStoreInExternalPackages);
			ENTITY_TEST_TRUE("the holder shares the world package only when inline", (Holder->GetPackage() == World->GetPackage()) == !bStoreInExternalPackages);

			{
				// The reference sweep runs when the cleanup batch goes out of scope.
				UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
				Destroy(EntityB, ReferenceCleanup);
			}

			ENTITY_TEST_TRUE("the entity went through the editor destroy", !IsValid(EntityB));
			ENTITY_TEST_NULL("reference should be null after EditorDestroy", Holder->ReferencedEntity);
		});

		It("Undo clear reference", [this]()
		{
			// RF_Transactional is required for two reasons: FClearDestroyedEntityRefs
			// only nulls references in transactional objects, and Modify() only writes to the
			// undo buffer when RF_Transactional is set (SaveToTransactionBuffer no-ops without it).
			verse::entity* EntityB = CreateEntity(TEXT("EntityB"));
			UEntityReferenceHolder* Holder = CreateHolder(TEXT("Holder"));
			Holder->ReferencedEntity = EntityB;

			GEditor->BeginTransaction(FText::FromString(TEXT("TestEditorDestroy")));
			{
				UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
				Destroy(EntityB, ReferenceCleanup);
			}
			GEditor->EndTransaction();

			ENTITY_TEST_NULL("reference is null after EditorDestroy", Holder->ReferencedEntity);

			GEditor->UndoTransaction();

			ENTITY_TEST_NOT_NULL("reference is restored after undo",Holder->ReferencedEntity.Get());
			ENTITY_TEST_TRUE("reference points back to original entity after undo",	Holder->ReferencedEntity == EntityB);
		});

		It("Redo clear reference", [this]()
		{
			verse::entity* EntityB = CreateEntity(TEXT("EntityB"));
			UEntityReferenceHolder* Holder = CreateHolder(TEXT("Holder"));
			Holder->ReferencedEntity = EntityB;

			GEditor->BeginTransaction(FText::FromString(TEXT("TestEditorDestroy")));
			{
				UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
				Destroy(EntityB, ReferenceCleanup);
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
			verse::entity* EntityA = CreateEntity(TEXT("EntityA"));
			verse::entity* EntityB = CreateEntity(TEXT("EntityB"));
			UEntityReferenceHolder* HolderA = CreateHolder(TEXT("HolderA"));
			UEntityReferenceHolder* HolderB = CreateHolder(TEXT("HolderB"));
			HolderA->ReferencedEntity = EntityA;
			HolderB->ReferencedEntity = EntityB;

			{
				UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
				Destroy(EntityA, ReferenceCleanup);
				Destroy(EntityB, ReferenceCleanup);

				// Still inside the batch: the single deferred sweep has not run yet, so references survive.
				ENTITY_TEST_TRUE("reference A still set before batch sweep", HolderA->ReferencedEntity == EntityA);
				ENTITY_TEST_TRUE("reference B still set before batch sweep", HolderB->ReferencedEntity == EntityB);
			}

			// The batch went out of scope: a single pass nulled both references.
			ENTITY_TEST_NULL("reference A nulled after batch sweep", HolderA->ReferencedEntity);
			ENTITY_TEST_NULL("reference B nulled after batch sweep", HolderB->ReferencedEntity);
		});
	});
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
