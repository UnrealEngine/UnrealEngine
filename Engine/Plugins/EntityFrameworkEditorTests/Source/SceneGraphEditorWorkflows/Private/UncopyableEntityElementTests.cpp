// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Editor.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTypedElementSupport.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Selection.h"

/**
 * The entity typed element refuses copy and duplicate (and so Alt+drag duplication) for entities that
 * UE::SceneGraphUtil::CanExportEntity says cannot be exported, as the entity proxy actor does through ShouldExport.
 * Callers that duplicate without asking first (the legacy gizmo's Alt+drag, the DUPLICATE command) are filtered by the
 * level editor's entity common actions customization instead.
 */
namespace UncopyableEntityElementTests
{
	static const TCHAR* const FullPackagePath = TEXT("Plugins/EntityFrameworkEditorTests/Content/SceneGraphEditorWorkflows");
	static const TCHAR* const TestMapName = TEXT("EntityEditorWorkflowTestLevel.umap");

	static bool LoadTestMap()
	{
		return FEditorFileUtils::LoadMap(FPaths::EngineDir() / FullPackagePath / TestMapName, false, false);
	}

	static TTypedElement<ITypedElementWorldInterface> GetWorldElement(const verse::entity* Entity)
	{
		const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/true);
		return UTypedElementRegistry::GetInstance()->GetElement<ITypedElementWorldInterface>(Handle);
	}

	enum class EExpectExport : uint8
	{
		Exportable,
		NotExportable
	};

	BEGIN_DEFINE_SPEC(FUncopyableEntityElementFixture, "SceneGraph.EditorWorkflows.UncopyableEntityElements", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		// Not GC-tracked: World is re-read from GWorld in every BeforeEach, and TempAssets only holds assets that are
		// created and force-deleted within one test.
		UWorld* World = nullptr;
		TArray<UObject*> TempAssets;
		IConsoleVariable* ExportCVar = nullptr;
		int32 SavedExportValue = 1;

		/** Checks that the entity element's copy and duplicate answers agree with CanExportEntity. */
		void ExpectElementMatchesExport(const verse::entity* Entity, const TCHAR* What, EExpectExport Expected)
		{
			const bool bCanExport = UE::SceneGraphUtil::CanExportEntity(Entity);
			if (!TestEqual(FString::Printf(TEXT("%s: precondition CanExportEntity"), What), bCanExport, Expected == EExpectExport::Exportable))
			{
				return;
			}
			TTypedElement<ITypedElementWorldInterface> Element = GetWorldElement(Entity);
			if (!TestTrue(FString::Printf(TEXT("%s has a world element"), What), Element.IsSet()))
			{
				return;
			}
			TestEqual(FString::Printf(TEXT("%s: CanCopyElement matches CanExportEntity"), What), Element.CanCopyElement(), bCanExport);
			TestEqual(FString::Printf(TEXT("%s: CanDuplicateElement matches CanExportEntity"), What), Element.CanDuplicateElement(), bCanExport);
		}

		/** Places an instance of a new prefab made from a parent with one child, and returns the instance's child entity. */
		verse::entity* CreatePrefabInstanceChild()
		{
			verse::entity* Parent = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("UncopyableParent")));
			if (!TestNotNull(TEXT("Parent entity"), Parent))
			{
				return nullptr;
			}
			verse::entity* Child = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("UncopyableChild")).SetParentEntity(Parent));
			if (!TestNotNull(TEXT("Child entity"), Child))
			{
				return nullptr;
			}
			const FString PrefabName = TEXT("UncopyablePrefab") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, FString(TEXT("/Game")) / PrefabName);
			if (!TestNotNull(TEXT("Prefab"), Prefab))
			{
				return nullptr;
			}
			TempAssets.Add(Prefab);
			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Parent, Prefab);
			if (!TestNotNull(TEXT("Prefab instance"), Instance))
			{
				return nullptr;
			}

			verse::entity* InstanceChild = nullptr;
			FForEachEntityHelper::ForEachEntity(TNotNull<verse::entity*>(Instance), [&InstanceChild](TNotNull<verse::entity*> ChildEntity)
			{
				InstanceChild = ChildEntity;
				return false;
			});
			TestNotNull(TEXT("Child entity inside the prefab instance"), InstanceChild);
			return InstanceChild;
		}
	END_DEFINE_SPEC(FUncopyableEntityElementFixture)

	void FUncopyableEntityElementFixture::Define()
	{
		BeforeEach([this]()
		{
			TestTrue(TEXT("Test map loads"), LoadTestMap());
			World = GWorld;
			ExportCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityExport"));
			TestNotNull(TEXT("SceneGraph.EntityExport cvar"), ExportCVar);
			SavedExportValue = ExportCVar ? ExportCVar->GetInt() : 1;
		});

		AfterEach([this]()
		{
			if (ExportCVar)
			{
				ExportCVar->Set(SavedExportValue, ECVF_SetByCode);
			}
			GEditor->GetSelectedActors()->DeselectAll();
			// Reload the map first so no live instance outlives its prefab when the assets are deleted.
			LoadTestMap();
			if (!TempAssets.IsEmpty())
			{
				ObjectTools::ForceDeleteObjects(TempAssets, false);
				TempAssets.Empty();
			}
		});

		It(TEXT("a child entity of a placed prefab instance cannot be copied or duplicated through its element"), [this]()
		{
			if (verse::entity* InstanceChild = CreatePrefabInstanceChild())
			{
				ExpectElementMatchesExport(InstanceChild, TEXT("prefab instance child"), EExpectExport::NotExportable);
			}
		});

		It(TEXT("duplicating a selected prefab instance child through the level editor's common actions creates nothing and deselects it"), [this]()
		{
			verse::entity* InstanceChild = CreatePrefabInstanceChild();
			if (!InstanceChild)
			{
				return;
			}
			TSharedPtr<ILevelEditor> LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).GetFirstLevelEditor();
			UTypedElementCommonActions* CommonActions = LevelEditor ? LevelEditor->GetCommonActions() : nullptr;
			UTypedElementSelectionSet* SelectionSet = LevelEditor ? LevelEditor->GetMutableElementSelectionSet() : nullptr;
			if (!CommonActions || !SelectionSet)
			{
				AddError(TEXT("No level editor common actions or selection set"));
				return;
			}

			GEditor->GetSelectedActors()->DeselectAll();
			UE::SceneGraphEditorUtil::AddEntityToLevelEditorSelection(InstanceChild);
			const FTypedElementHandle ChildHandle = UE::EntityTypedElementSupport::GetEntitySelectionElement(InstanceChild);
			if (!TestTrue(TEXT("Precondition: the prefab instance child is selected"), SelectionSet->IsElementSelected(ChildHandle, FTypedElementIsSelectedOptions())))
			{
				return;
			}

			// The legacy gizmo's Alt+drag and the DUPLICATE command make this call without checking CanDuplicateSelectedElements first.
			const TArray<FTypedElementHandle> NewElements = CommonActions->DuplicateSelectedElements(SelectionSet, World, FVector::ZeroVector);
			TestEqual(TEXT("Nothing is duplicated"), NewElements.Num(), 0);
			TestFalse(TEXT("The refused prefab instance child is deselected"), SelectionSet->IsElementSelected(ChildHandle, FTypedElementIsSelectedOptions()));
		});

		It(TEXT("with SceneGraph.EntityExport=0 no entity element can be copied or duplicated"), [this]()
		{
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("UncopyablePlain")));
			if (!TestNotNull(TEXT("Entity"), Entity) || !ExportCVar)
			{
				return;
			}
			ExportCVar->Set(0, ECVF_SetByCode);
			ExpectElementMatchesExport(Entity, TEXT("plain entity, export disabled"), EExpectExport::NotExportable);
		});

		It(TEXT("with SceneGraph.EntityExport=2 a plain entity element can still be copied and duplicated"), [this]()
		{
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("CopyablePlainAll")));
			if (!TestNotNull(TEXT("Entity"), Entity) || !ExportCVar)
			{
				return;
			}
			ExportCVar->Set(2, ECVF_SetByCode);
			ExpectElementMatchesExport(Entity, TEXT("plain entity, export all"), EExpectExport::Exportable);
		});

		It(TEXT("at the default SceneGraph.EntityExport a plain entity's element agrees with CanExportEntity"), [this]()
		{
			verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("CopyablePlainDefault")));
			if (!TestNotNull(TEXT("Entity"), Entity))
			{
				return;
			}
			ExpectElementMatchesExport(Entity, TEXT("plain entity, default export"), UE::SceneGraphUtil::CanExportEntity(Entity) ? EExpectExport::Exportable : EExpectExport::NotExportable);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
