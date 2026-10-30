// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Array.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/Transactor.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "EntityTypedElementSupport.h"
#include "Internationalization/Text.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "LevelEntityEditorWorkflowTests"

namespace FLevelEntityEditorWorkflowTests
{
	BEGIN_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture, "SceneGraph.EditorWorkflows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		ULevel* Level = nullptr;
		ALevelEntity* LevelEntityActor = nullptr;
		verse::entity* Root = nullptr;
		verse::entity* Child = nullptr;
		UEntityPrefab* LevelPrefab = nullptr;
		TUniquePtr<TGuardValue<bool>> AllowLevelEntityPrefabs;
		bool bLevelEntityWasPlain = false;

		TTypedElement<ITypedElementWorldInterface> GetWorldElement(TNotNull<const verse::entity*> Entity)
		{
			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/true);
			return UTypedElementRegistry::GetInstance()->GetElement<ITypedElementWorldInterface>(Handle);
		}

		// A prefab created from level_entity, made on demand by the cases that need one and released in AfterEach.
		TSubclassOf<verse::level_entity> GetLevelPrefabClass()
		{
			if (!LevelPrefab)
			{
				const FString PrefabName = FString::Printf(TEXT("LevelPrefabTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
				LevelPrefab = UE::SceneGraphUtil::CreatePrefabOfType(verse::level_entity::StaticClass(), PrefabName, TEXT("/Game/") + PrefabName);
				if (!TestNotNull(TEXT("Level prefab"), LevelPrefab) || !TestNotNull(TEXT("Level prefab class"), LevelPrefab->GeneratedClass.Get()))
				{
					return nullptr;
				}
			}
			return TSubclassOf<verse::level_entity>(LevelPrefab->GeneratedClass.Get());
		}

		verse::level_entity* ReplaceLevelEntityWithPrefab()
		{
			const TSubclassOf<verse::level_entity> LevelPrefabClass = GetLevelPrefabClass();
			if (!LevelPrefabClass)
			{
				return nullptr;
			}
			return UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, LevelPrefabClass);
		}

	END_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture)

	void FLevelEntityEditorWorkflowTestFixture::Define()
	{
		bEnableSkipIfError = true;

		Describe("Level Entity", [this]()
		{
			BeforeEach([this]()
			{
				AllowLevelEntityPrefabs = MakeUnique<TGuardValue<bool>>(UE::LevelEntityStatics::bAllowLevelEntityPrefabs, true);

				UWorld* World = GEditor->GetEditorWorldContext().World();
				if (!TestNotNull(TEXT("Editor world"), World))
				{
					return;
				}

				Level = World->PersistentLevel;
				LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Level);
				Root = LevelEntityActor->GetLevelEntity();
				if (!TestTrue(TEXT("The level entity starts out as a plain level_entity"), Root->GetClass() == verse::level_entity::StaticClass()))
				{
					return;
				}
				bLevelEntityWasPlain = true;
				Child = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World));
				TestNotNull(TEXT("Child entity"), Child);
			});

			AfterEach([this]()
			{
				// Leave the editor world the way it was found: a plain level_entity without the test child.
				if (LevelEntityActor)
				{
					if (bLevelEntityWasPlain && LevelEntityActor->GetLevelEntity()->GetClass() != verse::level_entity::StaticClass())
					{
						UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
					}
					if (Child)
					{
						LevelEntityActor->DestroyEntity(Child);
					}
				}

				if (LevelPrefab)
				{
					// The asset was never saved: take it back out of the asset registry, then drop the references that keep it
					// alive and the dirty flag, so it cannot prompt a save.
					FAssetRegistryModule::AssetDeleted(LevelPrefab);
					LevelPrefab->ClearFlags(RF_Public | RF_Standalone);
					LevelPrefab->GetPackage()->SetDirtyFlag(false);
				}

				Level = nullptr;
				LevelEntityActor = nullptr;
				Root = nullptr;
				Child = nullptr;
				LevelPrefab = nullptr;
				AllowLevelEntityPrefabs.Reset();
				bLevelEntityWasPlain = false;
			});

			It("The level entity displays the level's name", [this]()
			{
				const FText DisplayName = UE::SceneGraphEditorUtil::GetLevelEntityDisplayNameText(CastChecked<verse::level_entity>(Root));
				TestEqual(TEXT("Display name is the level package's short name"), DisplayName.ToString(), FPackageName::GetShortName(LevelEntityActor->GetLevel()->GetPackage()));
			});

			It("The level entity cannot be renamed", [this]()
			{
				TestFalse(TEXT("CanRenameEntity(level entity)"), UE::SceneGraphUtil::CanRenameEntity(Root));
				TestTrue(TEXT("CanRenameEntity(child)"), UE::SceneGraphUtil::CanRenameEntity(Child));
			});

			It("The level entity cannot be grouped under a new entity", [this]()
			{
				const TNotNull<verse::entity*> RootEntities[] = { Root };
				const TNotNull<verse::entity*> ChildEntities[] = { Child };

				TestFalse(TEXT("CanGroupEntities(level entity)"), UE::SceneGraphUtil::CanGroupEntities(RootEntities));
				TestTrue(TEXT("CanGroupEntities(child)"), UE::SceneGraphUtil::CanGroupEntities(ChildEntities));
			});

			It("The level entity cannot be turned into a prefab", [this]()
			{
				const TNotNull<verse::entity*> RootEntities[] = { Root };
				const TNotNull<verse::entity*> ChildEntities[] = { Child };

				TestFalse(TEXT("CanCreatePrefabFromEntities(level entity)"), UE::SceneGraphUtil::CanCreatePrefabFromEntities(RootEntities));
				TestTrue(TEXT("CanCreatePrefabFromEntities(child)"), UE::SceneGraphUtil::CanCreatePrefabFromEntities(ChildEntities));
			});

			It("The level entity's typed element refuses delete, move, duplicate and copy", [this]()
			{
				TTypedElement<ITypedElementWorldInterface> RootElement = GetWorldElement(Root);
				TTypedElement<ITypedElementWorldInterface> ChildElement = GetWorldElement(Child);
				if (!TestTrue(TEXT("Level entity world element"), RootElement.IsSet()) || !TestTrue(TEXT("Child world element"), ChildElement.IsSet()))
				{
					return;
				}

				TestFalse(TEXT("CanDeleteElement(level entity)"), RootElement.CanDeleteElement());
				TestFalse(TEXT("CanMoveElement(level entity)"), RootElement.CanMoveElement(ETypedElementWorldType::Editor));
				TestFalse(TEXT("CanDuplicateElement(level entity)"), RootElement.CanDuplicateElement());
				TestFalse(TEXT("CanCopyElement(level entity)"), RootElement.CanCopyElement());

				TestTrue(TEXT("CanDeleteElement(child)"), ChildElement.CanDeleteElement());
				TestTrue(TEXT("CanMoveElement(child)"), ChildElement.CanMoveElement(ETypedElementWorldType::Editor));
				TestTrue(TEXT("CanDuplicateElement(child)"), ChildElement.CanDuplicateElement());
				TestTrue(TEXT("CanCopyElement(child)"), ChildElement.CanCopyElement());
			});

			It("A level prefab cannot be placed as a child entity", [this]()
			{
				const TSubclassOf<verse::level_entity> LevelPrefabClass = GetLevelPrefabClass();
				if (!LevelPrefabClass)
				{
					return;
				}

				FText Reason;
				TestFalse(TEXT("CanParentInstance(level entity, level prefab)"), UE::SceneGraphUtil::CanParentInstance(TNotNull<const verse::entity*>(Root), LevelPrefabClass, &Reason));
				TestFalse(TEXT("The refusal gives a reason"), Reason.IsEmpty());
				TestFalse(TEXT("CanParentInstance(child, level prefab)"), UE::SceneGraphUtil::CanParentInstance(TNotNull<const verse::entity*>(Child), LevelPrefabClass));
				TestFalse(TEXT("CanParentInstance(level, level prefab)"), UE::SceneGraphUtil::CanParentInstance(TNotNull<const ULevel*>(Level), LevelPrefabClass));
				TestTrue(TEXT("CanParentInstance(level entity, entity)"), UE::SceneGraphUtil::CanParentInstance(TNotNull<const verse::entity*>(Root), verse::entity::StaticClass()));
			});

			It("Replacing the level entity with a level prefab keeps its name and children but not its components", [this]()
			{
				verse::component* LevelEntityComponent = UE::SceneGraphAPI::CreateComponent(Root, verse::test_component::StaticClass());
				if (!TestNotNull(TEXT("Component on the level entity"), LevelEntityComponent))
				{
					return;
				}

				verse::level_entity* PrefabLevelEntity = ReplaceLevelEntityWithPrefab();
				if (!PrefabLevelEntity)
				{
					return;
				}

				TestTrue(TEXT("A new level entity was created"), PrefabLevelEntity != Root);
				TestTrue(TEXT("The level entity is an instance of the prefab"), PrefabLevelEntity->GetClass() == LevelPrefab->GeneratedClass);
				TestTrue(TEXT("The actor references the new level entity"), LevelEntityActor->GetLevelEntity() == PrefabLevelEntity);
				TestEqual(TEXT("The level entity keeps its name"), PrefabLevelEntity->GetName(), FString(TEXT("LevelEntity")));
				TestTrue(TEXT("The level entity is a root entity"), PrefabLevelEntity->IsRootEntity());
				TestTrue(TEXT("The child is parented to the new level entity"), Child->GetParentNative() == PrefabLevelEntity);
				TestTrue(TEXT("The child is outered to the new level entity"), Child->GetOuter() == PrefabLevelEntity);
				TestNull(TEXT("The old level entity's component is not carried over"), PrefabLevelEntity->GetComponentByType<verse::test_component>());
				TestTrue(TEXT("The level entity is back in the scene"), LevelEntityActor->AreEntitiesInScene());
			});

			It("Replacing the level entity with its current class is a no-op", [this]()
			{
				verse::level_entity* SameLevelEntity = UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				TestTrue(TEXT("The existing level entity is returned"), SameLevelEntity == Root);
			});

			It("Resetting the level entity to the default class keeps its children", [this]()
			{
				if (!ReplaceLevelEntityWithPrefab())
				{
					return;
				}

				verse::level_entity* PlainLevelEntity = UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				TestTrue(TEXT("The level entity is a plain level_entity"), PlainLevelEntity->GetClass() == verse::level_entity::StaticClass());
				TestTrue(TEXT("The actor references the reset level entity"), LevelEntityActor->GetLevelEntity() == PlainLevelEntity);
				TestTrue(TEXT("The child is parented to the reset level entity"), Child->GetParentNative() == PlainLevelEntity);
			});

			It("Switching out a level prefab drops its template children and keeps the added ones", [this]()
			{
				const TSubclassOf<verse::level_entity> LevelPrefabClass = GetLevelPrefabClass();
				if (!LevelPrefabClass)
				{
					return;
				}

				// A child in the prefab's template is instanced into every instance of the prefab
				verse::entity* TemplateRoot = CastChecked<verse::entity>(LevelPrefabClass->GetDefaultObject());
				UE::SceneGraphAPI::CreateEntity(TNotNull<verse::entity*>(TemplateRoot), verse::entity::StaticClass(), "TemplateChild");

				verse::level_entity* PrefabLevelEntity = ReplaceLevelEntityWithPrefab();
				if (!PrefabLevelEntity)
				{
					return;
				}

				verse::entity* TemplateChild = nullptr;
				int32 ChildCount = 0;
				FForEachEntityHelper::ForEachEntity(TNotNull<verse::entity*>(PrefabLevelEntity), [&TemplateChild, &ChildCount](TNotNull<verse::entity*> ChildEntity)
				{
					++ChildCount;
					if (UE::SceneGraphUtil::IsPrefabInstanceDescendant(ChildEntity))
					{
						TemplateChild = ChildEntity;
					}
					return true;
				});
				TestEqual(TEXT("The prefab instance has the added child and its template child"), ChildCount, 2);
				if (!TestNotNull(TEXT("The template child was instanced"), TemplateChild))
				{
					return;
				}

				verse::level_entity* PlainLevelEntity = UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				ChildCount = 0;
				FForEachEntityHelper::ForEachEntity(TNotNull<verse::entity*>(PlainLevelEntity), [&ChildCount](TNotNull<verse::entity*> ChildEntity)
				{
					++ChildCount;
					return true;
				});
				TestEqual(TEXT("Only the added child moved over"), ChildCount, 1);
				TestTrue(TEXT("The added child is parented to the reset level entity"), Child->GetParentNative() == PlainLevelEntity);
				TestFalse(TEXT("The template child went with the prefab instance"), IsValid(TemplateChild));
			});

			It("Breaking a level prefab is refused and leaves the level entity alone", [this]()
			{
				verse::level_entity* PrefabLevelEntity = ReplaceLevelEntityWithPrefab();
				if (!PrefabLevelEntity)
				{
					return;
				}

				AddExpectedError(TEXT("can only be reset through Reset to Default Level Entity"), EAutomationExpectedErrorFlags::Contains, 1);
				TestNull(TEXT("BreakPrefab(level prefab instance)"), UE::SceneGraphEditorUtil::BreakPrefab(PrefabLevelEntity));
				TestTrue(TEXT("The level entity is still the prefab instance"), LevelEntityActor->GetLevelEntity() == PrefabLevelEntity);
				TestTrue(TEXT("The child is still parented to it"), Child->GetParentNative() == PrefabLevelEntity);
			});

			It("Replacing the level entity clears the undo history", [this]()
			{
				{
					FScopedTransaction Transaction(LOCTEXT("MoveChild", "Move Child"));
					Child->Modify();
				}
				if (!TestTrue(TEXT("There is something to undo"), GEditor->Trans->CanUndo()))
				{
					return;
				}

				if (!ReplaceLevelEntityWithPrefab())
				{
					return;
				}
				TestFalse(TEXT("Nothing is left to undo"), GEditor->Trans->CanUndo());
			});

			It("The level entity cannot be replaced while its entities are saved as external files", [this]()
			{
				Root->SetSaveOwnedEntitiesAsExternalFiles(true);
				ON_SCOPE_EXIT { Root->SetSaveOwnedEntitiesAsExternalFiles(false); };

				FText Reason;
				TestFalse(TEXT("CanReplaceLevelEntity(external files)"), UE::SceneGraphEditorUtil::CanReplaceLevelEntity(Level, &Reason));
				TestFalse(TEXT("The refusal gives a reason"), Reason.IsEmpty());

				Root->SetSaveOwnedEntitiesAsExternalFiles(false);
				TestTrue(TEXT("CanReplaceLevelEntity(internal files)"), UE::SceneGraphEditorUtil::CanReplaceLevelEntity(Level));
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
