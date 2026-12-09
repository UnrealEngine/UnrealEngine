// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Editor.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "FileHelpers.h"
#include "ILevelEditor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelEditor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Selection.h"
#include "Tag.h"
#include "Templates/Function.h"
#include "UObject/UObjectHash.h"
#include "VerseTagsTestUtil.h"

/** Copy/paste and duplicate of level entities through the level editor keep their tags as class default object references. */
namespace FTagEntityCopyPasteTests
{
	static const TCHAR* const FullPackagePath = TEXT("Plugins/EntityFrameworkEditorTests/Content/SceneGraphEditorWorkflows");
	static const TCHAR* const TestMapName = TEXT("EntityEditorWorkflowTestLevel.umap");

	static bool LoadTestMap()
	{
		return FEditorFileUtils::LoadMap(FPaths::EngineDir() / FullPackagePath / TestMapName, false, false);
	}

	static TArray<verse::entity*> EntitiesInWorld(const UWorld* World)
	{
		TArray<UObject*> Objects;
		GetObjectsOfClass(verse::entity::StaticClass(), Objects, /*bIncludeDerivedClasses*/ true, RF_DefaultSubObject | RF_ArchetypeObject);
		TArray<verse::entity*> Entities;
		for (UObject* Object : Objects)
		{
			verse::entity* Entity = CastChecked<verse::entity>(Object);
			if (Object->GetWorld() == World && IsValid(Entity) && !Entity->IsRootEntity())
			{
				Entities.Add(Entity);
			}
		}
		return Entities;
	}

	static bool HasTag(const verse::entity* Entity, UClass* TagClass)
	{
		return Entity && Entity->ContainsTag(TagClass) == TOptional<EVerseTrue>{ EVerseTrue::Value };
	}

	/** Tag objects outered under Entity. A tag referenced as a class default object is never among them. */
	static TArray<UObject*> OwnedTagInstances(const verse::entity* Entity)
	{
		TArray<UObject*> Subobjects;
		GetObjectsWithOuter(Entity, Subobjects, EGetObjectsFlags::IncludeNestedObjects);
		TArray<UObject*> TagInstances;
		for (UObject* Subobject : Subobjects)
		{
			if (Subobject->IsA<UVerseTagBase>())
			{
				TagInstances.Add(Subobject);
			}
		}
		return TagInstances;
	}

	BEGIN_DEFINE_SPEC(FTagEntityCopyPasteFixture, "SceneGraph.EditorWorkflows.TagEntityCopyPaste", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		UWorld* World = nullptr;
		UTypedElementCommonActions* CommonActions = nullptr;
		UTypedElementSelectionSet* SelectionSet = nullptr;
		UClass* TagClass = nullptr;
		UClass* ArchetypeTagClass = nullptr;
		TArray<UObject*> TempAssets;

		verse::entity* CreateTaggedEntity(const TCHAR* Name)
		{
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(Name));
			if (!TestNotNull(Name, Entity))
			{
				return nullptr;
			}
			Entity->AddTag(TagClass->GetDefaultObject<verse::tag>());
			TestTrue(TEXT("Source entity has the tag"), HasTag(Entity, TagClass));
			return Entity;
		}

		void Select(verse::entity* Entity)
		{
			GEditor->GetSelectedActors()->DeselectAll();
			UE::SceneGraphEditorUtil::AddEntityToLevelEditorSelection(Entity);
		}

		/** The one entity present after Action ran that was not present before. */
		verse::entity* NewEntityFrom(TFunctionRef<void()> Action)
		{
			const TArray<verse::entity*> Before = EntitiesInWorld(World);
			Action();
			verse::entity* NewEntity = nullptr;
			int32 NumNew = 0;
			for (verse::entity* Entity : EntitiesInWorld(World))
			{
				if (!Before.Contains(Entity))
				{
					NewEntity = Entity;
					++NumNew;
				}
			}
			TestEqual(TEXT("One new entity"), NumNew, 1);
			return NewEntity;
		}

		verse::entity* PasteCopyOf(verse::entity* Entity)
		{
			Select(Entity);
			FString Text;
			if (!TestTrue(TEXT("Copy to text"), CommonActions->CopySelectedElementsToString(SelectionSet, Text)))
			{
				return nullptr;
			}
			return NewEntityFrom([this, &Text]()
			{
				FTypedElementPasteOptions PasteOptions;
				PasteOptions.SelectionSetToModify = SelectionSet;
				CommonActions->PasteElements(SelectionSet, World, PasteOptions, &Text);
			});
		}

		verse::entity* DuplicateOf(verse::entity* Entity)
		{
			Select(Entity);
			return NewEntityFrom([this]()
			{
				CommonActions->DuplicateSelectedElements(SelectionSet, World, FVector::ZeroVector);
			});
		}

		/** The one entity in the world named Name, or null with a test failure. */
		verse::entity* FindEntityByName(FName Name)
		{
			TArray<verse::entity*> Matches;
			for (verse::entity* Entity : EntitiesInWorld(World))
			{
				if (Entity->GetFName() == Name)
				{
					Matches.Add(Entity);
				}
			}
			if (!TestEqual(FString::Printf(TEXT("One entity named %s"), *Name.ToString()), Matches.Num(), 1))
			{
				return nullptr;
			}
			return Matches[0];
		}

		void ExpectNoOwnedTagInstances(const verse::entity* Entity, const TCHAR* What)
		{
			TArray<FString> Paths;
			for (const UObject* TagInstance : OwnedTagInstances(Entity))
			{
				Paths.Add(TagInstance->GetPathName());
			}
			TestTrue(FString::Printf(TEXT("%s owns no tag instance, found: %s"), What, *FString::Join(Paths, TEXT(", "))), Paths.IsEmpty());
		}

		void ExpectTagAsClassDefaultObject(const verse::entity* Entity, const TCHAR* What)
		{
			TestTrue(FString::Printf(TEXT("%s has the tag"), What), HasTag(Entity, TagClass));
			ExpectNoOwnedTagInstances(Entity, What);
		}
	END_DEFINE_SPEC(FTagEntityCopyPasteFixture)

	void FTagEntityCopyPasteFixture::Define()
	{
		BeforeEach([this]()
		{
			TestTrue(TEXT("Test map loads"), LoadTestMap());
			World = GWorld;
			TagClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();
			ArchetypeTagClass = verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass();

			TSharedPtr<ILevelEditor> LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).GetFirstLevelEditor();
			CommonActions = LevelEditor ? LevelEditor->GetCommonActions() : nullptr;
			SelectionSet = LevelEditor ? LevelEditor->GetMutableElementSelectionSet() : nullptr;
			TestNotNull(TEXT("Level editor common actions"), CommonActions);
			TestNotNull(TEXT("Level editor selection set"), SelectionSet);
		});

		AfterEach([this]()
		{
			GEditor->GetSelectedActors()->DeselectAll();
			// Reload the map first so no live instance outlives its prefab when the assets are deleted.
			LoadTestMap();
			if (!TempAssets.IsEmpty())
			{
				ObjectTools::ForceDeleteObjects(TempAssets, false);
				TempAssets.Empty();
			}
		});

		It("a pasted entity keeps its tag as a class default object reference", [this]()
		{
			verse::entity* Source = CreateTaggedEntity(TEXT("TagPasteSource"));
			if (!Source)
			{
				return;
			}
			verse::entity* Pasted = PasteCopyOf(Source);
			if (!Pasted)
			{
				return;
			}
			ExpectTagAsClassDefaultObject(Pasted, TEXT("Pasted entity"));
			ExpectTagAsClassDefaultObject(Source, TEXT("Source entity"));
		});

		It("a duplicated entity keeps its tag as a class default object reference", [this]()
		{
			verse::entity* Source = CreateTaggedEntity(TEXT("TagDuplicateSource"));
			if (!Source)
			{
				return;
			}
			verse::entity* Duplicate = DuplicateOf(Source);
			if (!Duplicate)
			{
				return;
			}
			ExpectTagAsClassDefaultObject(Duplicate, TEXT("Duplicated entity"));
			ExpectTagAsClassDefaultObject(Source, TEXT("Source entity"));
		});

		It("a pasted prefab instance keeps inheriting tags added to the archetype", [this]()
		{
			verse::entity* Source = CreateTaggedEntity(TEXT("TagPastePrefabSource"));
			if (!Source)
			{
				return;
			}
			const FString PrefabName = TEXT("TagEntityCopyPastePrefab") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, FString(TEXT("/Game")) / PrefabName);
			if (!TestNotNull(TEXT("Prefab"), Prefab))
			{
				return;
			}
			TempAssets.Add(Prefab);
			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Source, Prefab);
			if (!TestNotNull(TEXT("Prefab instance"), Instance))
			{
				return;
			}
			TestTrue(TEXT("Instance inherits the tag"), HasTag(Instance, TagClass));
			const FName InstanceName = Instance->GetFName();

			verse::entity* Pasted = PasteCopyOf(Instance);
			if (!Pasted)
			{
				return;
			}
			const FName PastedName = Pasted->GetFName();
			ExpectTagAsClassDefaultObject(Pasted, TEXT("Pasted instance"));

			verse::entity* Archetype = Prefab->GeneratedClass ? Prefab->GeneratedClass->GetDefaultObject<verse::entity>() : nullptr;
			if (!TestNotNull(TEXT("Prefab archetype"), Archetype))
			{
				return;
			}
			Archetype->AddTag(ArchetypeTagClass->GetDefaultObject<verse::tag>());
			FKismetEditorUtilities::CompileBlueprint(Prefab, EBlueprintCompileOptions::SkipSave);

			// The compile reinstances the prefab's instances, so both are found again by name.
			Instance = FindEntityByName(InstanceName);
			Pasted = FindEntityByName(PastedName);
			if (!Instance || !Pasted)
			{
				return;
			}
			TestTrue(TEXT("Original instance received the archetype's new tag"), HasTag(Instance, ArchetypeTagClass));
			TestTrue(TEXT("Pasted instance received the archetype's new tag"), HasTag(Pasted, ArchetypeTagClass));
			TestTrue(TEXT("Pasted instance still has the original tag"), HasTag(Pasted, TagClass));
			ExpectNoOwnedTagInstances(Pasted, TEXT("Pasted instance"));
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
