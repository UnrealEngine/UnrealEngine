// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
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
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "ISolarisEditorModule.h"
#include "ISolarisModule.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PrefabTestComponents.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMVerseClass.h"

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

		// The test plugin can contain Verse, so a .verse file written to its content directory is compiled by the next build.
		static FString GetVerseSourcePath(const FString& ClassName)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EntityFrameworkEditorTests"));
			return Plugin.IsValid() ? FPaths::Combine(Plugin->GetContentDir(), ClassName + TEXT(".verse")) : FString();
		}

		bool WriteVerseComponent(const FString& SourcePath, const FString& ClassName, TConstArrayView<const TCHAR*> Fields)
		{
			FString Source = TEXT("using { /Verse.org/SceneGraph }\n\n");
			Source += ClassName + TEXT(" := class<final_super>(component):\n");
			for (const TCHAR* Field : Fields)
			{
				Source += FString::Printf(TEXT("    %s\n"), Field);
			}
			return TestTrue(TEXT("Write the Verse source file"), FFileHelper::SaveStringToFile(Source, *SourcePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		}

		// Builds Verse the way the editor's Build Verse button does.
		bool BuildVerse()
		{
			// The asset registry only sees a .verse file written at runtime after a forced rescan.
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EntityFrameworkEditorTests"));
			if (!TestTrue(TEXT("Test plugin"), Plugin.IsValid()))
			{
				return false;
			}
			FString MountedAssetPath = Plugin->GetMountedAssetPath();
			MountedAssetPath.RemoveFromEnd(TEXT("/"), ESearchCase::CaseSensitive);
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
			AssetRegistry.ScanPathsSynchronous({ MountedAssetPath }, /*bForceRescan*/true);
			AddInfo(FString::Printf(TEXT("%s has Verse files: %s"), *MountedAssetPath, AssetRegistry.HasVerseFiles(FName(MountedAssetPath), /*bRecursive*/true) ? TEXT("yes") : TEXT("no")));
			ISolarisModule::Get().InvalidateCachedAllVersePackages();
			return TestTrue(TEXT("Verse build succeeded"), ISolarisEditorModule::Get().BuildScripts());
		}

		// Commits an edit to the component's Value field the way the details panel does.
		void EditValueAsInDetailsPanel(TNotNull<verse::component*> Component)
		{
			FProperty* ValueProperty = nullptr;
			for (TFieldIterator<FProperty> It(Component->GetClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				if (It->GetName().Contains(TEXT("Value")))
				{
					ValueProperty = *It;
					break;
				}
			}
			if (!TestNotNull(TEXT("Value property"), ValueProperty))
			{
				return;
			}

			FEditPropertyChain Chain;
			Chain.AddTail(ValueProperty);
			Component->PreEditChange(Chain);
			if (FInt64Property* IntProperty = CastField<FInt64Property>(ValueProperty))
			{
				IntProperty->SetPropertyValue_InContainer(Component, IntProperty->GetPropertyValue_InContainer(Component) + 1);
			}
			FPropertyChangedEvent Event(ValueProperty, EPropertyChangeType::ValueSet);
			FPropertyChangedChainEvent ChainEvent(Chain, Event);
			Component->PostEditChangeChainProperty(ChainEvent);
		}

		// The established entity behaviour: a committed component edit tears the owning entity down and brings it back up.
		void TestComponentEditReinitializes(TNotNull<verse::entity*> Owner)
		{
			verse::component* Component = UE::SceneGraphAPI::CreateComponent(Owner, verse::lifecycle_counting_test_component::StaticClass());
			if (!TestNotNull(TEXT("Counting component"), Component)
				|| !TestTrue(TEXT("The component starts out in the scene"), Component->IsInScene().IsSet()))
			{
				return;
			}
			verse::entity* const OwnerParent = Owner->GetParentNative();

			verse::lifecycle_counting_test_component::ResetCounters();
			EditValueAsInDetailsPanel(Component);

			TestEqual(TEXT("RemovingFromScene calls"), verse::lifecycle_counting_test_component::RemovingFromSceneCount, 1);
			TestEqual(TEXT("Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 1);
			TestEqual(TEXT("Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 1);
			TestEqual(TEXT("AddedToScene calls"), verse::lifecycle_counting_test_component::AddedToSceneCount, 1);
			TestTrue(TEXT("The component is back in the scene"), Component->IsInScene().IsSet());
			TestTrue(TEXT("The owner keeps its parent"), Owner->GetParentNative() == OwnerParent);
			TestTrue(TEXT("The child is still parented to the level entity"), Child->GetParentNative() == Root);
			TestTrue(TEXT("The level entity is in the scene"), LevelEntityActor->AreEntitiesInScene());

			if (Component->IsInScene().IsSet())
			{
				Component->RemoveFromEntity();
			}
		}

		// The class from the latest build; the classes it replaced are flagged as having a newer version.
		static UClass* FindLiveVerseClass(const FString& ClassName)
		{
			for (TObjectIterator<UVerseClass> It; It; ++It)
			{
				if (It->GetName() == ClassName && !It->HasAnyClassFlags(CLASS_NewerVersionExists))
				{
					return *It;
				}
			}
			return nullptr;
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

			It("Simulated reinstancing of a component class on the level entity puts the new component back in the scene", [this]()
			{
				verse::component* OldComponent = UE::SceneGraphAPI::CreateComponent(Root, verse::prefab_test_component::StaticClass());
				if (!TestNotNull(TEXT("Component on the level entity"), OldComponent)
					|| !TestTrue(TEXT("The component starts out in the scene"), OldComponent->IsInScene().IsSet()))
				{
					return;
				}

				// A Verse rebuild of the component's class goes through the same reinstancer (FSolarisRuntime::ProcessReinstancingQueue).
				// Only this test's component moves to the new class.
				TArray<UObject*> OtherInstances;
				GetObjectsOfClass(verse::prefab_test_component::StaticClass(), OtherInstances, /*bIncludeDerivedClasses*/false);
				OtherInstances.Remove(OldComponent);
				const TSet<UObject*> InstancesThatShouldUseOldClass(OtherInstances);
				FReplaceInstancesOfClassParameters Params;
				Params.InstancesThatShouldUseOldClass = &InstancesThatShouldUseOldClass;
				FBlueprintCompileReinstancer::ReplaceInstancesOfClass(verse::prefab_test_component::StaticClass(), verse::hidden_in_editor_prefab_test_component::StaticClass(), Params);

				verse::component* NewComponent = Root->GetComponentByType<verse::hidden_in_editor_prefab_test_component>();
				if (!TestNotNull(TEXT("The level entity holds the reinstanced component"), NewComponent))
				{
					return;
				}
				if (TestTrue(TEXT("The reinstanced component is back in the scene"), NewComponent->IsInScene().IsSet()))
				{
					NewComponent->RemoveFromEntity();
				}
			});

			It("A committed property edit re-initialises a component on a child entity", [this]()
			{
				TestComponentEditReinitializes(Child);
			});

			It("With the level entity shown in the outliner, a committed property edit re-initialises a component on the level entity as on any other entity", [this]()
			{
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				TestComponentEditReinitializes(Root);
			});

			It("With the level entity hidden from the outliner, a committed property edit leaves the level entity alone", [this]()
			{
				TGuardValue<bool> HideLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, false);
				verse::component* Component = UE::SceneGraphAPI::CreateComponent(Root, verse::lifecycle_counting_test_component::StaticClass());
				if (!TestNotNull(TEXT("Counting component"), Component))
				{
					return;
				}

				verse::lifecycle_counting_test_component::ResetCounters();
				EditValueAsInDetailsPanel(Component);

				TestEqual(TEXT("Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 0);
				TestEqual(TEXT("Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 0);
				TestTrue(TEXT("The component is still in the scene"), Component->IsInScene().IsSet());
				Component->RemoveFromEntity();
			});

			It("Rebuilding the Verse class of a component on the level entity puts the new component back in the scene", [this]()
			{
				const FString ClassName = TEXT("level_entity_reinstance_test_component");
				const FString SourcePath = GetVerseSourcePath(ClassName);
				if (!TestFalse(TEXT("Test plugin content directory"), SourcePath.IsEmpty()))
				{
					return;
				}

				ON_SCOPE_EXIT
				{
					IFileManager::Get().Delete(*SourcePath);
					BuildVerse();
				};

				if (!WriteVerseComponent(SourcePath, ClassName, { TEXT("Value : int = 0") }) || !BuildVerse())
				{
					return;
				}
				UClass* ComponentClass = FindLiveVerseClass(ClassName);
				if (!TestNotNull(TEXT("Verse component class"), ComponentClass))
				{
					return;
				}

				verse::component* OldComponent = UE::SceneGraphAPI::CreateComponent(Root, ComponentClass);
				if (!TestNotNull(TEXT("Component on the level entity"), OldComponent)
					|| !TestTrue(TEXT("The component starts out in the scene"), OldComponent->IsInScene().IsSet()))
				{
					return;
				}

				// Adding a field changes the class layout, so the build reinstances the component.
				if (!WriteVerseComponent(SourcePath, ClassName, { TEXT("Value : int = 0"), TEXT("AddedValue : int = 0") }) || !BuildVerse())
				{
					return;
				}
				UClass* RebuiltClass = FindLiveVerseClass(ClassName);
				if (!TestNotNull(TEXT("Rebuilt Verse component class"), RebuiltClass))
				{
					return;
				}

				verse::component* NewComponent = Root->GetComponentByType(TSubclassOf<verse::component>(RebuiltClass));
				if (!TestNotNull(TEXT("The level entity holds the rebuilt component"), NewComponent))
				{
					return;
				}
				AddInfo(FString::Printf(TEXT("The build reinstanced the component %s"), NewComponent == OldComponent ? TEXT("in place") : TEXT("into a new object")));
				if (TestTrue(TEXT("The rebuilt component is in the scene"), NewComponent->IsInScene().IsSet()))
				{
					NewComponent->RemoveFromEntity();
				}
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
