// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/Transactor.h"
#include "EditorLevelUtils.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "EntityTypedElementSupport.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "ISolarisEditorModule.h"
#include "ISolarisModule.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "LevelEntity.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "OverriddenObjectsExternalPackageHelpers.h"
#include "PrefabTestComponents.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "SimulationEntity.h"
#include "SolarisLoadCompilerModule.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UniquePtr.h"
#include "TransformEntityComponent.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMExecutionBlock.h"
#include "VerseVM/VVMExecutionContext.h"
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
		FString SavedMapPackageName;
		FString SavedMapFilename;

		UWorld* GetEditorWorld() const
		{
			return GEditor->GetEditorWorldContext().World();
		}

		ALevelEntity* GetEditorLevelEntityActor() const
		{
			UWorld* World = GetEditorWorld();
			return World ? ALevelEntity::GetLevelEntityActor(World->PersistentLevel) : nullptr;
		}

		bool IsLevelEntityActorSaveable(const ALevelEntity* Actor) const
		{
			return !Actor->HasAnyFlags(RF_Transient) && !Actor->GetRootComponent()->HasAnyFlags(RF_Transient);
		}

		// Maps are saved under a mount point in the automation transient folder rather than /Temp, which the asset registry refuses to
		// scan when a map with entities in their own packages loads them, or /Game, which leaves files in Content if the editor dies.
		// Content validation skips this folder and the automation controller empties it at the start of each session.
		static constexpr const TCHAR* SavedMapMountPoint = TEXT("/LevelEntityEditorWorkflowTests/");

		static FString GetSavedMapMountDir()
		{
			return FPaths::AutomationTransientDir() / TEXT("LevelEntityEditorWorkflowTests");
		}

		// The mount point stays registered for the rest of the session: the asset registry reports a saved package a tick or more
		// later, and looking the package up once its mount point is gone logs a warning. FTestAssetSandbox mounts the same kind of
		// folder but unregisters it when destroyed, which logs that warning once per spec when it is destroyed in AfterEach.
		static void RegisterSavedMapMountPoint()
		{
			if (!FPackageName::MountPointExists(SavedMapMountPoint))
			{
				IFileManager::Get().MakeDirectory(*GetSavedMapMountDir(), /*Tree*/true);
				FPackageName::RegisterMountPoint(SavedMapMountPoint, GetSavedMapMountDir());
			}
		}

		// Saves the editor world under SavedMapFilename, like Save As, so no map that was loaded from disk is written.
		bool SaveEditorMap()
		{
			return TestTrue(TEXT("The map was saved"), FEditorFileUtils::SaveMap(GetEditorWorld(), SavedMapFilename));
		}

		// Adds a new streamed sublevel, offset from the persistent level, and makes it the current level, as Levels > Create New does.
		// It is saved next to the map, under the folder AfterEach deletes.
		ULevel* AddStreamedSublevel()
		{
			const FString SublevelFilename = FPackageName::LongPackageNameToFilename(GetSublevelPackageName(), FPackageName::GetMapPackageExtension());
			ULevelStreaming* LevelStreaming = UEditorLevelUtils::CreateNewStreamingLevelForWorld(*GetEditorWorld(), ULevelStreamingAlwaysLoaded::StaticClass(),
				SublevelFilename, /*bMoveSelectedActorsIntoNewLevel*/false, /*InTemplateWorld*/nullptr, /*bInUseSaveAs*/false, /*InPreSaveLevelOperation*/{},
				FTransform(FVector(1000.0, 0.0, 0.0)));
			ULevel* Sublevel = LevelStreaming ? LevelStreaming->GetLoadedLevel() : nullptr;
			TestNotNull(TEXT("Streamed sublevel"), Sublevel);
			return Sublevel;
		}

		ULevel* GetEditorSublevel() const
		{
			const TArray<ULevelStreaming*>& StreamingLevels = GetEditorWorld()->GetStreamingLevels();
			return StreamingLevels.Num() == 1 ? StreamingLevels[0]->GetLoadedLevel() : nullptr;
		}

		FString GetSublevelPackageName() const
		{
			return SavedMapPackageName / TEXT("Sublevel");
		}

		// Saves only the packages that are dirty, as Save All does.
		bool SaveDirtyPackages(const TArray<UPackage*>& Packages)
		{
			return TestTrue(TEXT("The dirty packages were saved"), UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty*/true));
		}

		// Leaves the saved map and loads it again from disk.
		bool ReloadEditorMap()
		{
			GEditor->NewMap();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			// If the old map were still in memory, loading would hand it back and the test would pass without reading the file
			if (!TestNull(TEXT("The saved map is no longer in memory"), FindPackage(nullptr, *SavedMapPackageName))
				|| !TestNull(TEXT("The saved sublevel is no longer in memory"), FindPackage(nullptr, *GetSublevelPackageName())))
			{
				return false;
			}
			return TestTrue(TEXT("The saved map was loaded"), FEditorFileUtils::LoadMap(SavedMapFilename, false, false));
		}

		bool HasChildNamed(TNotNull<verse::entity*> Parent, const FName ChildName) const
		{
			bool bFound = false;
			FForEachEntityHelper::ForEachEntity(Parent, [&bFound, ChildName](TNotNull<verse::entity*> ChildEntity)
			{
				bFound = ChildEntity->GetFName() == ChildName;
				return !bFound;
			});
			return bFound;
		}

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
				// Digits rather than Short: Short GUIDs can contain '-', which prefab names reject.
				const FString PrefabName = FString::Printf(TEXT("LevelPrefabTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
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

		// Valid children only: GetEntities skips dead entries.
		static int32 GetNumChildEntities(TNotNull<const verse::entity*> Entity)
		{
			TArray<TNonNullPtr<verse::entity>> Children;
			Entity->GetEntities(Children);
			return Children.Num();
		}

		// An empty transaction is discarded, and undo would then revert an earlier one, so the cases check theirs was recorded.
		// Assumes the buffer is not trimming old entries, which it only does at its memory limit.
		static int32 GetNumUndoableTransactions()
		{
			return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
		}

		void RemoveCountingComponentFromLevelEntity()
		{
			if (verse::component* Remaining = Root->GetComponentByType<verse::lifecycle_counting_test_component>())
			{
				Remaining->RemoveFromEntity();
			}
		}

		// Without the flag, undo of a component add still passes its undo half through the component's own record, and only redo fails.
		bool TestLevelEntityIsTransactional()
		{
			return TestTrue(TEXT("The level entity is transactional"), Root->HasAnyFlags(RF_Transactional));
		}

		void TestLevelEntityAndChildInScene(const TCHAR* When)
		{
			TestTrue(FString::Printf(TEXT("%s, the level entity is in the scene"), When), Root->IsInScene());
			TestTrue(FString::Printf(TEXT("%s, the child is parented to the level entity"), When), Child->GetParentNative() == Root);
			TestTrue(FString::Printf(TEXT("%s, the child is in the scene"), When), Child->IsInScene());
		}

		static TArray<FString> GetComponentClassNames(TNotNull<const verse::entity*> Entity)
		{
			TArray<FString> Names;
			for (const TNonNullPtr<verse::component>& Component : Entity->GetComponents())
			{
				Names.Add(Component->GetClass()->GetName());
			}
			Names.Sort();
			return Names;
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

		// Builds Verse, expecting the build to reinstance, and checks when the build let Verse run: its reinstancing pass reaches
		// its listeners with the execution block released, and every build phase starts with the block held.
		bool BuildVerseAndTestReinstancingRunsUnblocked()
		{
			int32 NumReplacedWhileReleased = 0;
			int32 NumReinstancedWhileReleased = 0;
			int32 NumPhasesStarted = 0;
			int32 NumPhasesStartedUnblocked = 0;
			int32 NumOpenPhases = 0;

			// Reinstancing also runs once the build has returned, with no block left to release, so only broadcasts made inside a
			// build phase count.
			const auto CountIfReleasedByBuild = [&NumOpenPhases](int32& Count)
			{
				if (NumOpenPhases > 0 && !verse::IsExecutionBlocked())
				{
					++Count;
				}
			};
			const FDelegateHandle ReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddLambda(
				[&](const FCoreUObjectDelegates::FReplacementObjectMap&) { CountIfReleasedByBuild(NumReplacedWhileReleased); });
			const FDelegateHandle ReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddLambda(
				[&](const FCoreUObjectDelegates::FReplacementObjectMap&) { CountIfReleasedByBuild(NumReinstancedWhileReleased); });
			ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
			const FDelegateHandle BuildStatisticHandle = CompilerModule.OnBuildStatistic().AddLambda(
				[&](const TSharedRef<FSolBuildResults>&, const uLang::SBuildEventInfo& EventInfo)
				{
					if (EventInfo.Type == uLang::EBuildEvent::PhaseStarted)
					{
						++NumPhasesStarted;
						++NumOpenPhases;
						if (!verse::IsExecutionBlocked())
						{
							++NumPhasesStartedUnblocked;
						}
					}
					else if (EventInfo.Type == uLang::EBuildEvent::PhaseCompleted)
					{
						--NumOpenPhases;
					}
				});

			const bool bBuilt = BuildVerse();

			FCoreUObjectDelegates::OnObjectsReplaced.Remove(ReplacedHandle);
			FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ReinstancedHandle);
			CompilerModule.OnBuildStatistic().Remove(BuildStatisticHandle);

			TestTrue(TEXT("OnObjectsReplaced ran inside the build with Verse execution allowed"), NumReplacedWhileReleased > 0);
			TestTrue(TEXT("OnObjectsReinstanced ran inside the build with Verse execution allowed"), NumReinstancedWhileReleased > 0);
			TestTrue(TEXT("The build started phases"), NumPhasesStarted > 0);
			TestEqual(TEXT("Build phases that started with Verse execution allowed"), NumPhasesStartedUnblocked, 0);
			TestFalse(TEXT("Verse execution is blocked after the build"), verse::IsExecutionBlocked());
			return bBuilt;
		}

		// Puts a component of a new Verse class on Owner, then adds a field to the class and builds again, which reinstances the
		// component. Returns false once a step has failed. The caller deletes SourcePath and builds once more to drop the class.
		bool RebuildVerseComponentOn(TNotNull<verse::entity*> Owner, const FString& ClassName, const FString& SourcePath,
			verse::component*& OutOldComponent, UClass*& OutRebuiltClass)
		{
			if (!WriteVerseComponent(SourcePath, ClassName, { TEXT("Value : int = 0") }) || !BuildVerse())
			{
				return false;
			}
			UClass* ComponentClass = FindLiveVerseClass(ClassName);
			if (!TestNotNull(TEXT("Verse component class"), ComponentClass))
			{
				return false;
			}

			OutOldComponent = UE::SceneGraphAPI::CreateComponent(Owner, ComponentClass);
			if (!TestNotNull(TEXT("Component on the owner"), OutOldComponent)
				|| !TestTrue(TEXT("The component starts out in the scene"), OutOldComponent->IsInScene().IsSet()))
			{
				return false;
			}

			// Adding a field changes the class layout, so the build reinstances the component.
			if (!WriteVerseComponent(SourcePath, ClassName, { TEXT("Value : int = 0"), TEXT("AddedValue : int = 0") })
				|| !BuildVerseAndTestReinstancingRunsUnblocked())
			{
				return false;
			}
			OutRebuiltClass = FindLiveVerseClass(ClassName);
			return TestNotNull(TEXT("Rebuilt Verse component class"), OutRebuiltClass);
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

				// The level entity's recorded state references entities destroyed above outside a transaction, so undoing past this
				// point would bring them back. The replace cases already reset the history, so no case relies on it surviving.
				GEditor->ResetTransaction(LOCTEXT("ResetAfterLevelEntityTest", "Level entity test cleanup"));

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

			It("Replacing the level entity while its entities are saved as external files preserves external packages", [this]()
			{
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(Root, true);
				ON_SCOPE_EXIT
				{
					if (LevelEntityActor)
					{
						UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(LevelEntityActor->GetLevelEntity(), false);
					}
				};

				TestTrue(TEXT("CanReplaceLevelEntity(external files)"), UE::SceneGraphEditorUtil::CanReplaceLevelEntity(Level));
				if (!TestTrue(TEXT("Child starts out in an external package"), Child->IsPackageExternal()))
				{
					return;
				}

				UPackage* OriginalChildPackage = Child->GetExternalPackage();
				const FString OriginalPackageName = OriginalChildPackage->GetName();

				auto CountDeletePlaceholders = [](const UPackage* Package)
				{
					int32 Count = 0;
					ForEachObjectWithPackage(Package, [Package, &Count](UObject* Object)
					{
						if (FExternalObjectsOverrideHelper::IsDeletePlaceholder(Object, Package))
						{
							++Count;
						}
						return true;
					});
					return Count;
				};

				verse::level_entity* PrefabLevelEntity = ReplaceLevelEntityWithPrefab();
				if (!PrefabLevelEntity)
				{
					return;
				}

				TestTrue(TEXT("New prefab level entity keeps external files enabled"), PrefabLevelEntity->GetSaveOwnedEntitiesAsExternalFiles());
				TestTrue(TEXT("Child remains externally packaged after swap"), Child->IsPackageExternal());
				TestEqual(TEXT("Child keeps its package name"), Child->GetPackage()->GetName(), OriginalPackageName);
				TestEqual(TEXT("Child is back in the same package"), Child->GetExternalPackage(), OriginalChildPackage);
				TestFalse(TEXT("Reused package is not garbage"), OriginalChildPackage->HasAnyFlags(RF_MirroredGarbage));
				TestTrue(TEXT("Never-saved package still counts as newly created"), OriginalChildPackage->HasAnyPackageFlags(PKG_NewlyCreated));
				TestEqual(TEXT("No delete placeholder remains after swap"), CountDeletePlaceholders(OriginalChildPackage), 0);

				// Reset back to plain level_entity and verify external files are still preserved.
				verse::level_entity* PlainLevelEntity = UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				TestTrue(TEXT("Reset level entity keeps external files enabled"), PlainLevelEntity->GetSaveOwnedEntitiesAsExternalFiles());
				TestEqual(TEXT("Child is still in the same package after reset"), Child->GetExternalPackage(), OriginalChildPackage);
				TestEqual(TEXT("No delete placeholder remains after reset"), CountDeletePlaceholders(OriginalChildPackage), 0);
			});

			It("Replacing the level entity with an on-disk external child revives its package without flagging it newly created", [this]()
			{
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(Root, true);
				FString PretendSavedFilename;
				ON_SCOPE_EXIT
				{
					if (LevelEntityActor)
					{
						UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(LevelEntityActor->GetLevelEntity(), false);
					}
					if (!PretendSavedFilename.IsEmpty())
					{
						IFileManager::Get().Delete(*PretendSavedFilename);
					}
				};

				if (!TestTrue(TEXT("Child starts out in an external package"), Child->IsPackageExternal()))
				{
					return;
				}

				UPackage* OriginalChildPackage = Child->GetExternalPackage();
				OriginalChildPackage->ClearPackageFlags(PKG_NewlyCreated);
				PretendSavedFilename = FPackageName::LongPackageNameToFilename(OriginalChildPackage->GetName(), FPackageName::GetAssetPackageExtension());
				if (!TestTrue(TEXT("Stand-in saved file created on disk"), FFileHelper::SaveStringToFile(FString(), *PretendSavedFilename)))
				{
					return;
				}

				auto CountDeletePlaceholders = [](const UPackage* Package)
				{
					int32 Count = 0;
					ForEachObjectWithPackage(Package, [Package, &Count](UObject* Object)
					{
						if (FExternalObjectsOverrideHelper::IsDeletePlaceholder(Object, Package))
						{
							++Count;
						}
						return true;
					});
					return Count;
				};

				verse::level_entity* PrefabLevelEntity = ReplaceLevelEntityWithPrefab();
				if (!PrefabLevelEntity)
				{
					return;
				}

				TestTrue(TEXT("New prefab level entity keeps external files enabled"), PrefabLevelEntity->GetSaveOwnedEntitiesAsExternalFiles());
				TestEqual(TEXT("Child took over its on-disk package"), Child->GetExternalPackage(), OriginalChildPackage);
				TestEqual(TEXT("Delete placeholder was discarded"), CountDeletePlaceholders(OriginalChildPackage), 0);
				TestFalse(TEXT("On-disk package is not flagged newly created"), OriginalChildPackage->HasAnyPackageFlags(PKG_NewlyCreated));
				TestTrue(TEXT("Package is dirty so the child gets written back"), OriginalChildPackage->IsDirty());

				verse::level_entity* PlainLevelEntity = UE::SceneGraphEditorUtil::ReplaceLevelEntity(Level, verse::level_entity::StaticClass());
				TestTrue(TEXT("Reset level entity keeps external files enabled"), PlainLevelEntity->GetSaveOwnedEntitiesAsExternalFiles());
				TestEqual(TEXT("Child kept its on-disk package after reset"), Child->GetExternalPackage(), OriginalChildPackage);
				TestEqual(TEXT("No delete placeholder remains after reset"), CountDeletePlaceholders(OriginalChildPackage), 0);
				TestFalse(TEXT("On-disk package is still not flagged newly created after reset"), OriginalChildPackage->HasAnyPackageFlags(PKG_NewlyCreated));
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

				verse::component* OldComponent = nullptr;
				UClass* RebuiltClass = nullptr;
				if (!RebuildVerseComponentOn(Root, ClassName, SourcePath, OldComponent, RebuiltClass))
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

			// The simulation entity tears the replaced component down, which runs Verse. Nothing brings the new component back up,
			// because the simulation entity itself is not replaced.
			It("Rebuilding the Verse class of a component on the simulation entity reinstances it with Verse execution allowed", [this]()
			{
				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(GetEditorWorld());
				if (!TestNotNull(TEXT("Root simulation entity"), SimulationEntity))
				{
					return;
				}

				const FString ClassName = TEXT("simulation_entity_reinstance_test_component");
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

				verse::component* OldComponent = nullptr;
				UClass* RebuiltClass = nullptr;
				if (!RebuildVerseComponentOn(SimulationEntity, ClassName, SourcePath, OldComponent, RebuiltClass))
				{
					return;
				}

				if (verse::component* NewComponent = SimulationEntity->GetComponentByType(TSubclassOf<verse::component>(RebuiltClass)))
				{
					NewComponent->RemoveFromEntity();
				}
			});

			// Undo of component and child edits on the level entity relies on this; UVerseClass::CallInitInstanceFunctions sets it.
			It("A newly created level entity is transactional", [this]()
			{
				FEntityTestHelpers::FEntityTestContext TestContext(EWorldType::Editor, /*bSetAsGWorld*/false, /*bBeginPlay*/false);
				const ALevelEntity* NewLevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(TestContext.TestWorld->PersistentLevel);
				TestTrue(TEXT("The new level entity is transactional"), NewLevelEntityActor->GetLevelEntity()->HasAnyFlags(RF_Transactional));
			});

			// The undo cases below query objects that undo or redo marks garbage; nothing in them runs GC, so the pointers stay usable.
			It("With the level entity shown in the outliner, undoing a component add on the level entity takes the component away and redo brings it back", [this]()
			{
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				if (!TestLevelEntityIsTransactional())
				{
					return;
				}
				const int32 NumComponentsBefore = Root->GetComponents().Num();
				const int32 NumUndoableBefore = GetNumUndoableTransactions();

				verse::component* Component = nullptr;
				{
					const FScopedTransaction Transaction(LOCTEXT("AddComponent", "Add Component"));
					Component = UE::SceneGraphAPI::CreateComponent(Root, verse::lifecycle_counting_test_component::StaticClass());
				}
				if (!TestNotNull(TEXT("Counting component"), Component))
				{
					return;
				}
				ON_SCOPE_EXIT { RemoveCountingComponentFromLevelEntity(); };
				if (!TestTrue(TEXT("The component starts out in the scene"), Component->IsInScene().IsSet())
					|| !TestEqual(TEXT("The add was recorded as a transaction"), GetNumUndoableTransactions(), NumUndoableBefore + 1))
				{
					return;
				}

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction()))
				{
					return;
				}
				TestNull(TEXT("After undo, the level entity has no counting component"), Root->GetComponentByType<verse::lifecycle_counting_test_component>());
				TestEqual(TEXT("After undo, the level entity's component count"), Root->GetComponents().Num(), NumComponentsBefore);
				TestFalse(TEXT("After undo, the component is out of the scene"), Component->IsInScene().IsSet());
				TestEqual(TEXT("After undo, Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 1);
				TestEqual(TEXT("After undo, Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 0);
				TestLevelEntityAndChildInScene(TEXT("After undo"));

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction()))
				{
					return;
				}
				TestTrue(TEXT("After redo, the level entity holds the component again"), Root->GetComponentByType<verse::lifecycle_counting_test_component>() == Component);
				TestEqual(TEXT("After redo, the level entity's component count"), Root->GetComponents().Num(), NumComponentsBefore + 1);
				TestTrue(TEXT("After redo, the component is in the scene"), Component->IsInScene().IsSet());
				TestEqual(TEXT("After redo, Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 1);
				TestEqual(TEXT("After redo, Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 0);
				TestLevelEntityAndChildInScene(TEXT("After redo"));
			});

			It("With the level entity shown in the outliner, undoing a component removal on the level entity brings the component back and redo takes it away", [this]()
			{
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				if (!TestLevelEntityIsTransactional())
				{
					return;
				}

				verse::component* Component = UE::SceneGraphAPI::CreateComponent(Root, verse::lifecycle_counting_test_component::StaticClass());
				if (!TestNotNull(TEXT("Counting component"), Component))
				{
					return;
				}
				ON_SCOPE_EXIT { RemoveCountingComponentFromLevelEntity(); };
				if (!TestTrue(TEXT("The component starts out in the scene"), Component->IsInScene().IsSet()))
				{
					return;
				}
				const int32 NumComponentsBefore = Root->GetComponents().Num();
				const int32 NumUndoableBefore = GetNumUndoableTransactions();

				{
					const FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
					if (!TestTrue(TEXT("DestroyComponent"), UE::SceneGraphAPI::DestroyComponent(Root, Component)))
					{
						return;
					}
				}
				if (!TestEqual(TEXT("The removal was recorded as a transaction"), GetNumUndoableTransactions(), NumUndoableBefore + 1))
				{
					return;
				}

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction()))
				{
					return;
				}
				TestTrue(TEXT("After undo, the level entity holds the component again"), Root->GetComponentByType<verse::lifecycle_counting_test_component>() == Component);
				TestEqual(TEXT("After undo, the level entity's component count"), Root->GetComponents().Num(), NumComponentsBefore);
				TestTrue(TEXT("After undo, the component is in the scene"), Component->IsInScene().IsSet());
				TestEqual(TEXT("After undo, Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 1);
				TestEqual(TEXT("After undo, Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 0);
				TestLevelEntityAndChildInScene(TEXT("After undo"));

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction()))
				{
					return;
				}
				TestNull(TEXT("After redo, the level entity has no counting component"), Root->GetComponentByType<verse::lifecycle_counting_test_component>());
				TestEqual(TEXT("After redo, the level entity's component count"), Root->GetComponents().Num(), NumComponentsBefore - 1);
				TestFalse(TEXT("After redo, the component is out of the scene"), Component->IsInScene().IsSet());
				TestEqual(TEXT("After redo, Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 1);
				TestEqual(TEXT("After redo, Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 0);
				TestLevelEntityAndChildInScene(TEXT("After redo"));
			});

			// With the level entity shown in the outliner, undo of a top-level change re-initialises the whole level entity; it must
			// neither lose nor duplicate a child.
			It("With the level entity shown in the outliner, undoing and redoing entity creation keeps the level entity's children consistent", [this]()
			{
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				if (!TestLevelEntityIsTransactional())
				{
					return;
				}
				// Counts the re-initialisation of the existing child, which must happen exactly once per step: zero means the level entity
				// was not re-initialised, two means it was re-added twice. It goes away with the child in AfterEach. A counting component
				// left on the level entity by an earlier failure would be counted too.
				if (!TestNull(TEXT("No counting component on the level entity"), Root->GetComponentByType<verse::lifecycle_counting_test_component>())
					|| !TestNotNull(TEXT("Counting component on the child"), UE::SceneGraphAPI::CreateComponent(Child, verse::lifecycle_counting_test_component::StaticClass())))
				{
					return;
				}
				const int32 NumChildrenBefore = GetNumChildEntities(Root);
				const int32 NumUndoableBefore = GetNumUndoableTransactions();

				verse::entity* NewEntity = nullptr;
				{
					const FScopedTransaction Transaction(LOCTEXT("CreateEntity", "Create Entity"));
					NewEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Level->GetWorld()));
				}
				if (!TestNotNull(TEXT("New entity"), NewEntity))
				{
					return;
				}
				ON_SCOPE_EXIT
				{
					// Not a null check: if redo fails, the undo has left the entity marked garbage.
					if (IsValid(NewEntity))
					{
						LevelEntityActor->DestroyEntity(NewEntity);
					}
				};
				TestEqual(TEXT("After creation, child count"), GetNumChildEntities(Root), NumChildrenBefore + 1);
				if (!TestEqual(TEXT("The creation was recorded as a transaction"), GetNumUndoableTransactions(), NumUndoableBefore + 1))
				{
					return;
				}

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction()))
				{
					return;
				}
				TestEqual(TEXT("After undo, child count"), GetNumChildEntities(Root), NumChildrenBefore);
				TestEqual(TEXT("After undo, the child's Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 1);
				TestEqual(TEXT("After undo, the child's Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 1);
				TestFalse(TEXT("After undo, the new entity is out of the scene"), NewEntity->IsInScene());
				TestLevelEntityAndChildInScene(TEXT("After undo"));

				verse::lifecycle_counting_test_component::ResetCounters();
				if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction()))
				{
					return;
				}
				TestEqual(TEXT("After redo, child count"), GetNumChildEntities(Root), NumChildrenBefore + 1);
				TestEqual(TEXT("After redo, the child's Uninitializing calls"), verse::lifecycle_counting_test_component::UninitializingCount, 1);
				TestEqual(TEXT("After redo, the child's Initialized calls"), verse::lifecycle_counting_test_component::InitializedCount, 1);
				TestTrue(TEXT("After redo, the new entity is in the scene"), NewEntity->IsInScene());
				TestLevelEntityAndChildInScene(TEXT("After redo"));
			});

			// The editor's Create Entity opens its transaction before the level's level entity actor exists, so the actor is spawned inside it.
			It("With the level entity shown in the outliner, undoing the entity creation that spawned a level's level entity leaves the level entity in the scene", [this]()
			{
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				FEntityTestHelpers::FEntityTestContext TestContext(EWorldType::Editor, /*bSetAsGWorld*/false, /*bBeginPlay*/false);
				// Runs before the test world is destroyed, so the buffer does not keep its objects alive.
				ON_SCOPE_EXIT { GEditor->ResetTransaction(LOCTEXT("ResetAfterNewLevelTest", "Level entity test cleanup")); };
				UWorld* NewWorld = TestContext.TestWorld;
				const int32 NumUndoableBefore = GetNumUndoableTransactions();

				verse::entity* FirstEntity = nullptr;
				{
					const FScopedTransaction Transaction(LOCTEXT("CreateEntity", "Create Entity"));
					FirstEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(NewWorld));
				}
				if (!TestNotNull(TEXT("First entity"), FirstEntity)
					|| !TestTrue(TEXT("The first entity starts out in the scene"), FirstEntity->IsInScene())
					|| !TestEqual(TEXT("The creation was recorded as a transaction"), GetNumUndoableTransactions(), NumUndoableBefore + 1))
				{
					return;
				}
				const verse::entity* NewLevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(NewWorld->PersistentLevel)->GetLevelEntity();
				const TArray<FString> ComponentsBefore = GetComponentClassNames(NewLevelEntity);

				if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction()))
				{
					return;
				}
				TestTrue(TEXT("After undo, the level entity is initialised"), NewLevelEntity->IsInitialized());
				TestTrue(TEXT("After undo, the level entity is in the scene"), NewLevelEntity->IsInScene());
				TestEqual(TEXT("After undo, the level entity keeps its components"), GetComponentClassNames(NewLevelEntity), ComponentsBefore);
				TestEqual(TEXT("After undo, the level entity has no children"), GetNumChildEntities(NewLevelEntity), 0);
				TestFalse(TEXT("After undo, the first entity is out of the scene"), FirstEntity->IsInScene());

				if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction()))
				{
					return;
				}
				TestTrue(TEXT("After redo, the level entity is in the scene"), NewLevelEntity->IsInScene());
				TestEqual(TEXT("After redo, the level entity keeps its components"), GetComponentClassNames(NewLevelEntity), ComponentsBefore);
				TestTrue(TEXT("After redo, the first entity is a child of the level entity"), FirstEntity->GetParentNative() == NewLevelEntity);
				TestTrue(TEXT("After redo, the first entity is in the scene"), FirstEntity->IsInScene());

				// Undo again, so the level is back to having only the level entity, then check a new entity comes up.
				TestTrue(TEXT("Undo again"), GEditor->UndoTransaction());
				TestTrue(TEXT("After the second undo, the level entity is in the scene"), NewLevelEntity->IsInScene());
				const verse::entity* SecondEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(NewWorld));
				TestTrue(TEXT("An entity created after the undo is in the scene"), SecondEntity && SecondEntity->IsInScene());
			});
		});

		// The level entity actor is left out of a save while its level entity has nothing to save, and otherwise behaves like any
		// actor: content added to it dirties the level. These cases save a new map to a temporary file and load it back, so they
		// check what a user sees after reopening the map.
		Describe("Level Entity save and reload", [this]()
		{
			BeforeEach([this]()
			{
				GEditor->NewMap();
				RegisterSavedMapMountPoint();
				SavedMapPackageName = FString(SavedMapMountPoint) / FString::Printf(TEXT("Map_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
				SavedMapFilename = FPackageName::LongPackageNameToFilename(SavedMapPackageName, FPackageName::GetMapPackageExtension());

				GetEditorWorld()->PersistentLevel->GetPackage()->SetDirtyFlag(false);
				ALevelEntity* Actor = ALevelEntity::GetOrCreateLevelEntityActor(GetEditorWorld()->PersistentLevel);
				TestTrue(TEXT("A new map's level entity actor is saveable"), IsLevelEntityActorSaveable(Actor));
				TestFalse(TEXT("Creating the level entity actor did not dirty the map"), Actor->GetPackage()->IsDirty());
			});

			AfterEach([this]()
			{
				GEditor->NewMap();
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				if (!SavedMapFilename.IsEmpty())
				{
					// Only this spec's files: the map, and the folder the packages of entities saved in their own package and the sublevel go in
					IFileManager::Get().Delete(*SavedMapFilename, /*RequireExists*/false, /*EvenReadOnly*/true, /*Quiet*/true);
					IFileManager::Get().DeleteDirectory(*FPaths::GetBaseFilename(SavedMapFilename, /*bRemovePath*/false), /*RequireExists*/false, /*Tree*/true);
				}
				SavedMapPackageName.Reset();
				SavedMapFilename.Reset();
			});

			It("A component added to the level entity of a new map is saved with the map", [this]()
			{
				ALevelEntity* Actor = GetEditorLevelEntityActor();
				Actor->GetPackage()->SetDirtyFlag(false);
				TestNotNull(TEXT("Component on the level entity"), UE::SceneGraphAPI::CreateComponent(Actor->GetLevelEntity(), verse::test_component::StaticClass()));
				TestTrue(TEXT("Adding the component dirtied the map"), Actor->GetPackage()->IsDirty());

				if (!SaveEditorMap() || !ReloadEditorMap())
				{
					return;
				}

				ALevelEntity* LoadedActor = GetEditorLevelEntityActor();
				if (!TestNotNull(TEXT("The reloaded map has a level entity actor"), LoadedActor))
				{
					return;
				}
				TestTrue(TEXT("The level entity actor was loaded from the map"), LoadedActor->HasAnyFlags(RF_WasLoaded));
				TestNotNull(TEXT("The component was saved"), LoadedActor->GetLevelEntity()->GetComponentByType<verse::test_component>());
			});

			It("A component added after the last entity was deleted and the map saved is saved with the map", [this]()
			{
				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(GetEditorWorld()));
				if (!TestNotNull(TEXT("Entity"), Entity) || !SaveEditorMap())
				{
					return;
				}

				// With nothing left to save, the save leaves the actor out, and the actor is saveable again afterwards
				ALevelEntity* Actor = GetEditorLevelEntityActor();
				Actor->DestroyEntity(Entity);
				if (!SaveEditorMap()
					|| !TestTrue(TEXT("The actor is saveable after a save without content"), IsLevelEntityActorSaveable(Actor))
					|| !TestFalse(TEXT("The saved map is not dirty"), Actor->GetPackage()->IsDirty()))
				{
					return;
				}

				TestNotNull(TEXT("Component on the level entity"), UE::SceneGraphAPI::CreateComponent(Actor->GetLevelEntity(), verse::test_component::StaticClass()));
				TestTrue(TEXT("Adding the component dirtied the map"), Actor->GetPackage()->IsDirty());

				if (!SaveEditorMap() || !ReloadEditorMap())
				{
					return;
				}

				ALevelEntity* LoadedActor = GetEditorLevelEntityActor();
				if (!TestNotNull(TEXT("The reloaded map has a level entity actor"), LoadedActor))
				{
					return;
				}
				TestNotNull(TEXT("The component was saved"), LoadedActor->GetLevelEntity()->GetComponentByType<verse::test_component>());
			});

			It("A component whose add was undone, the map saved, and the add redone is saved with the map", [this]()
			{
				// Undo only puts a component back into the scene on the level entity with the level entity shown in the outliner
				TGuardValue<bool> ShowLevelEntity(UE::LevelEntityStatics::bShowLevelEntityInOutliner, true);
				ALevelEntity* Actor = GetEditorLevelEntityActor();
				TNotNull<verse::entity*> LevelEntity = Actor->GetLevelEntity();

				// Saving first gives the map its name, so the saves below don't rename it
				if (!SaveEditorMap())
				{
					return;
				}

				{
					const FScopedTransaction Transaction(LOCTEXT("AddComponent", "Add Component"));
					TestNotNull(TEXT("Component on the level entity"), UE::SceneGraphAPI::CreateComponent(LevelEntity, verse::test_component::StaticClass()));
				}

				// With nothing left after the undo, the save leaves the actor out
				if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction())
					|| !TestNull(TEXT("After undo, the level entity has no component"), LevelEntity->GetComponentByType<verse::test_component>())
					|| !SaveEditorMap())
				{
					return;
				}

				if (!TestTrue(TEXT("Redo"), GEditor->RedoTransaction())
					|| !TestNotNull(TEXT("After redo, the level entity has the component again"), LevelEntity->GetComponentByType<verse::test_component>()))
				{
					return;
				}
				TestTrue(TEXT("The actor is saveable after the redo"), IsLevelEntityActorSaveable(Actor));
				TestTrue(TEXT("The redo dirtied the map"), Actor->GetPackage()->IsDirty());

				if (!SaveDirtyPackages({ Actor->GetPackage() }) || !ReloadEditorMap())
				{
					return;
				}

				ALevelEntity* LoadedActor = GetEditorLevelEntityActor();
				if (!TestNotNull(TEXT("The reloaded map has a level entity actor"), LoadedActor))
				{
					return;
				}
				TestTrue(TEXT("The level entity actor was loaded from the map"), LoadedActor->HasAnyFlags(RF_WasLoaded));
				TestNotNull(TEXT("The component was saved"), LoadedActor->GetLevelEntity()->GetComponentByType<verse::test_component>());
			});

			It("An entity saved in its own package, added after the setting was turned on and saved, is saved with the map", [this]()
			{
				ALevelEntity* Actor = GetEditorLevelEntityActor();
				TNotNull<verse::entity*> LevelEntity = Actor->GetLevelEntity();

				// Saving first gives the map the name the entities' packages go under
				if (!SaveEditorMap())
				{
					return;
				}

				// Turning the setting on is an edit to the level entity, so it dirties the map, which then saves the actor with the setting
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(LevelEntity, true);
				if (!TestTrue(TEXT("Turning on saving entities in their own packages dirtied the map"), Actor->GetPackage()->IsDirty())
					|| !SaveDirtyPackages({ Actor->GetPackage() }))
				{
					return;
				}

				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(GetEditorWorld()));
				if (!TestNotNull(TEXT("Entity"), Entity) || !TestTrue(TEXT("The entity is saved in its own package"), Entity->IsPackageExternal()))
				{
					return;
				}

				// Adding the entity dirties only its own package, so Save All leaves the map alone: the actor must already be on disk
				const FName EntityName = Entity->GetFName();
				if (!SaveDirtyPackages({ Actor->GetPackage(), Entity->GetExternalPackage() }) || !ReloadEditorMap())
				{
					return;
				}

				ALevelEntity* LoadedActor = GetEditorLevelEntityActor();
				if (!TestNotNull(TEXT("The reloaded map has a level entity actor"), LoadedActor))
				{
					return;
				}
				TestTrue(TEXT("The level entity actor was loaded from the map"), LoadedActor->HasAnyFlags(RF_WasLoaded));
				TestTrue(TEXT("The entity was saved"), HasChildNamed(LoadedActor->GetLevelEntity(), EntityName));
			});

			It("Previewing an entity placement in a streamed sublevel leaves the sublevel unchanged", [this]()
			{
				ULevel* Sublevel = SaveEditorMap() ? AddStreamedSublevel() : nullptr;
				if (!Sublevel
					|| !TestNull(TEXT("The new sublevel has no level entity actor"), ALevelEntity::GetLevelEntityActor(Sublevel))
					|| !TestFalse(TEXT("The new sublevel was saved clean"), Sublevel->GetPackage()->IsDirty()))
				{
					return;
				}

				// Dragging an entity over the viewport creates a transient preview entity in the current level (UEntityPlacementFactory),
				// creating the level's level entity actor if it has none
				verse::entity* PreviewEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Sublevel).SetEntityFlags(RF_Transient));
				ALevelEntity* Actor = ALevelEntity::GetLevelEntityActor(Sublevel);
				if (!TestNotNull(TEXT("Preview entity"), PreviewEntity) || !TestNotNull(TEXT("The preview created the sublevel's level entity actor"), Actor))
				{
					return;
				}

				// When the drag ends, FLevelEditorViewportClient::DestroyDropPreviewElements deletes the preview through its world element interface
				TTypedElement<ITypedElementWorldInterface> PreviewElement = GetWorldElement(PreviewEntity);
				if (!TestTrue(TEXT("Preview entity world element"), PreviewElement.IsSet()))
				{
					return;
				}
				FTypedElementDeletionOptions DeletionOptions;
				DeletionOptions
					.SetWarnAboutReferences(false)
					.SetWarnAboutSoftReferences(false);
				TestTrue(TEXT("The preview entity was deleted"), PreviewElement.DeleteElement(GetEditorWorld(), GEditor->GetSelectedActors()->GetElementSelectionSet(), DeletionOptions));
				TestFalse(TEXT("The level entity has no children left"), Actor->GetLevelEntity()->HasEntities());

				TestNotNull(TEXT("The level entity has the transform component holding the sublevel's transform"), Actor->GetLevelEntity()->GetComponentByType<verse::transform_component>());
				TestFalse(TEXT("The sublevel is not dirty"), Sublevel->GetPackage()->IsDirty());

				// When the sublevel is saved for some other reason, the actor holding only the sublevel's transform is left out
				if (!SaveEditorMap()
					|| !TestTrue(TEXT("The sublevel was saved"), UEditorLoadingAndSavingUtils::SavePackages({ Sublevel->GetPackage() }, /*bOnlyDirty*/false))
					|| !ReloadEditorMap())
				{
					return;
				}

				ULevel* LoadedSublevel = GetEditorSublevel();
				if (!TestNotNull(TEXT("The reloaded sublevel"), LoadedSublevel))
				{
					return;
				}
				const ALevelEntity* LoadedActor = ALevelEntity::GetLevelEntityActor(LoadedSublevel);
				TestTrue(TEXT("No level entity actor was saved with the sublevel"), !LoadedActor || !LoadedActor->HasAnyFlags(RF_WasLoaded));
			});

			It("An entity placed in a streamed sublevel is saved with the sublevel", [this]()
			{
				ULevel* Sublevel = SaveEditorMap() ? AddStreamedSublevel() : nullptr;
				if (!Sublevel)
				{
					return;
				}

				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(Sublevel));
				ALevelEntity* Actor = ALevelEntity::GetLevelEntityActor(Sublevel);
				if (!TestNotNull(TEXT("Entity"), Entity) || !TestNotNull(TEXT("The sublevel's level entity actor"), Actor))
				{
					return;
				}
				TestTrue(TEXT("Placing the entity dirtied the sublevel"), Sublevel->GetPackage()->IsDirty());

				const FName EntityName = Entity->GetFName();
				if (!SaveEditorMap()
					|| !TestTrue(TEXT("The sublevel was saved"), UEditorLoadingAndSavingUtils::SavePackages({ Sublevel->GetPackage() }, /*bOnlyDirty*/false))
					|| !ReloadEditorMap())
				{
					return;
				}

				ULevel* LoadedSublevel = GetEditorSublevel();
				ALevelEntity* LoadedActor = LoadedSublevel ? ALevelEntity::GetLevelEntityActor(LoadedSublevel) : nullptr;
				if (!TestNotNull(TEXT("The reloaded sublevel"), LoadedSublevel) || !TestNotNull(TEXT("The reloaded sublevel has a level entity actor"), LoadedActor))
				{
					return;
				}
				TestTrue(TEXT("The level entity actor was loaded from the sublevel"), LoadedActor->HasAnyFlags(RF_WasLoaded));
				TestTrue(TEXT("The entity was saved"), HasChildNamed(LoadedActor->GetLevelEntity(), EntityName));
			});

			It("A level entity with only transient components is not saved", [this]()
			{
				ALevelEntity* Actor = GetEditorLevelEntityActor();
				TNotNull<verse::entity*> LevelEntity = Actor->GetLevelEntity();

				verse::component* TransientComponent = UE::SceneGraphAPI::ConstructComponent(LevelEntity, verse::test_component::StaticClass());
				if (!TestNotNull(TEXT("Constructed component"), TransientComponent))
				{
					return;
				}
				TransientComponent->SetFlags(RF_Transient);
				TestTrue(TEXT("The transient component was added"), LevelEntity->AddComponentsNative({ TNotNull<verse::component*>(TransientComponent) }));
				TestFalse(TEXT("Adding a transient component did not dirty the map"), Actor->GetPackage()->IsDirty());

				if (!SaveEditorMap() || !ReloadEditorMap())
				{
					return;
				}

				const ALevelEntity* LoadedActor = GetEditorLevelEntityActor();
				TestTrue(TEXT("No level entity actor was saved with the map"), !LoadedActor || !LoadedActor->HasAnyFlags(RF_WasLoaded));
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
