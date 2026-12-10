// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTypedElementSupport.h"
#include "FileHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelEditorSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "UObject/UObjectHash.h"

/**
 * Tests that a selected prefab instance keeps a consistent selection state when its prefab is recompiled and the instance is reinstanced.
 */
namespace FPrefabReinstanceSelectionTests
{
	static const TCHAR* const FullPackagePath = TEXT("Plugins/EntityFrameworkEditorTests/Content/SceneGraphEditorWorkflows");
	static const TCHAR* const TestMapName = TEXT("EntityEditorWorkflowTestLevel.umap");

	static bool LoadTestMap()
	{
		return FEditorFileUtils::LoadMap(FPaths::EngineDir() / FullPackagePath / TestMapName, false, false);
	}

	static UTypedElementSelectionSet* GetLevelSelectionSet()
	{
		ULevelEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
		return Subsystem ? Subsystem->GetSelectionSet() : nullptr;
	}

	// Reinstancing replaces the entity objects, so look the instances up by name afterwards.
	static verse::entity* FindEntityByName(const UWorld* World, FName Name)
	{
		TArray<UObject*> Objects;
		GetObjectsOfClass(verse::entity::StaticClass(), Objects, true, RF_DefaultSubObject | RF_ArchetypeObject);
		for (UObject* Object : Objects)
		{
			verse::entity* Entity = CastChecked<verse::entity>(Object);
			if (Object->GetWorld() == World && IsValid(Entity) && Entity->GetFName() == Name)
			{
				return Entity;
			}
		}
		return nullptr;
	}

	BEGIN_DEFINE_SPEC(FPrefabReinstanceSelectionFixture, "SceneGraph.EditorWorkflows.PrefabReinstanceSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		UWorld* World = nullptr;
		UEntityPrefab* Prefab = nullptr;
		FName NameA;
		FName NameB;

		/** True when the level editor selection set holds the entity's selection element. */
		bool IsInSelectionSet(const verse::entity* Entity) const
		{
			const UTypedElementSelectionSet* SelectionSet = GetLevelSelectionSet();
			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::GetEntitySelectionElement(Entity);
			return SelectionSet && Handle && SelectionSet->GetSelectedElementHandles().Contains(Handle);
		}
	END_DEFINE_SPEC(FPrefabReinstanceSelectionFixture)

	void FPrefabReinstanceSelectionFixture::Define()
	{
		BeforeEach([this]()
		{
			TestTrue(TEXT("Test map loads"), LoadTestMap());
			World = GWorld;
			TestNotNull(TEXT("Level editor selection set"), GetLevelSelectionSet());

			const FString PrefabName = FString(TEXT("PrefabReinstanceSelection")) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, FString(TEXT("/Game")) / PrefabName);
			if (!TestNotNull(TEXT("Prefab"), Prefab))
			{
				return;
			}

			verse::entity* Source = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("PrefabInstanceA")));
			verse::entity* A = UE::SceneGraphUtil::CreatePrefabFromEntity(Source, Prefab);
			if (!TestNotNull(TEXT("Instance A"), A) || !TestNotNull(TEXT("Prefab generated class"), Prefab->GeneratedClass.Get()))
			{
				return;
			}
			verse::entity* B = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World, Prefab->GeneratedClass.Get()).SetEntityName(TEXT("PrefabInstanceB")));
			if (!TestNotNull(TEXT("Instance B"), B))
			{
				return;
			}
			NameA = A->GetFName();
			NameB = B->GetFName();

			GEditor->SelectNone(true, true, false);
			UE::SceneGraphEditorUtil::AddEntityToLevelEditorSelection(A);
			TestTrue(TEXT("Instance A is in the selection set"), IsInSelectionSet(A));
			TestTrue(TEXT("Instance A is selected in data storage"), UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(A));
		});

		AfterEach([this]()
		{
			GEditor->SelectNone(true, true, false);
			LoadTestMap();
			if (IsValid(Prefab))
			{
				TArray<UObject*> Assets = { Prefab };
				ObjectTools::ForceDeleteObjects(Assets, false);
			}
			Prefab = nullptr;
		});

		It(TEXT("A selected prefab instance stays selected and can be deselected after its prefab is recompiled"), [this]()
		{
			if (!Prefab || NameA.IsNone() || NameB.IsNone())
			{
				return;
			}

			FKismetEditorUtilities::CompileBlueprint(Prefab, EBlueprintCompileOptions::SkipSave);

			verse::entity* A = FindEntityByName(World, NameA);
			verse::entity* B = FindEntityByName(World, NameB);
			if (!TestNotNull(TEXT("Instance A after recompiling"), A) || !TestNotNull(TEXT("Instance B after recompiling"), B))
			{
				return;
			}

			TestTrue(TEXT("Instance A is still in the selection set"), IsInSelectionSet(A));
			TestTrue(TEXT("Instance A is still selected in data storage"), UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(A));

			GEditor->SelectNone(true, true, false);
			TestFalse(TEXT("Select None removes instance A from the selection set"), IsInSelectionSet(A));
			TestFalse(TEXT("Select None deselects instance A in data storage"), UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(A));

			UE::SceneGraphEditorUtil::AddEntityToLevelEditorSelection(B);
			TestTrue(TEXT("Instance B is selected"), IsInSelectionSet(B) && UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(B));
			TestFalse(TEXT("Selecting instance B does not select instance A"), UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(A));
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
