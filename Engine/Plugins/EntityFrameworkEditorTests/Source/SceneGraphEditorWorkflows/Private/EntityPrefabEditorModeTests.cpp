// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "ObjectTools.h"
#include "PrefabTestComponents.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraphUtil.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::EntityPrefabEditorModeTests
{
	struct FNestedPrefabState
	{
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TStrongObjectPtr<UEntityPrefab> InnerPrefab;
		TStrongObjectPtr<UEntityPrefab> OuterPrefab;
		TStrongObjectPtr<UEntityPrefabEditorMode> Mode;
		FName NestedName;
		int32 FramesToWait = 0;
	};

	static UEntityPrefab* CreatePrefabFromRoot(verse::entity* Root, const FString& BaseName, verse::entity*& OutInstance)
	{
		const FString Name = BaseName + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, TEXT("/Game") / Name);
		OutInstance = Prefab ? UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab) : nullptr;
		return Prefab;
	}

	/** The nested prefab instance owned by the outer prefab's class default object. */
	static verse::entity* FindNestedInOuterArchetype(const FNestedPrefabState& State)
	{
		verse::entity* OuterCDO = Cast<verse::entity>(State.OuterPrefab->GeneratedClass->GetDefaultObject());
		for (TNonNullPtr<verse::entity> Child : OuterCDO->GetEntities())
		{
			if (Child->GetFName() == State.NestedName)
			{
				return Child;
			}
		}
		return nullptr;
	}

	/** Counts the TEDS component rows under Entity's subtree, and how many of them are hidden in the editor. */
	static void CountComponentRows(verse::entity* Entity, int32& OutRows, int32& OutHidden)
	{
		using namespace UE::Editor::DataStorage;
		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		OutRows = 0;
		OutHidden = 0;
		if (!Entity)
		{
			return;
		}
		FForEachEntityHelper::ForEachEntityAndDescendants(Entity, [Storage, Compatibility, &OutRows, &OutHidden](TNotNull<verse::entity*> Other)
		{
			FForEachEntityComponentHelper::ForEachComponent(Other, [Storage, Compatibility, &OutRows, &OutHidden](TNotNull<verse::component*> Component)
			{
				const RowHandle Row = Compatibility->FindRowWithCompatibleObject(Component);
				if (const FVisibleInEditorColumn* Visibility = Storage->IsRowAvailable(Row) ? Storage->GetColumn<FVisibleInEditorColumn>(Row) : nullptr)
				{
					++OutRows;
					OutHidden += Visibility->bIsVisibleInEditor ? 0 : 1;
				}
				return true;
			});
			return true;
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityPrefabEditorModeNestedVisibleAfterSaveTest,
	"SceneGraph.EntityPrefabEditorMode.NestedPrefabVisibleAfterSaveFromNestedLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Saving from a nested level steps out of both levels and compiles the outer prefab in the same frame (UEntityPrefab::PreSaveRoot).
 * The nested prefab inside the outer archetype must be visible again afterwards, or the next edit in place draws it hidden.
 */
bool FEntityPrefabEditorModeNestedVisibleAfterSaveTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityPrefabEditorModeTests;

	TSharedRef<FNestedPrefabState> State = MakeShared<FNestedPrefabState>();
	State->TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
	UWorld* World = State->TestContext->TestWorld;

	// Inner prefab: Root -> Leaf, both with a component. Outer prefab: OuterRoot -> inner instance.
	verse::entity* InnerRoot = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("InnerRoot")));
	verse::entity* Leaf = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("Leaf")).SetParentEntity(InnerRoot));
	verse::entity* OuterRoot = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("OuterRoot")));
	if (!TestTrue(TEXT("Entities are created."), InnerRoot && Leaf && OuterRoot))
	{
		return false;
	}
	UE::SceneGraphAPI::CreateComponent(InnerRoot, verse::prefab_test_component::StaticClass());
	UE::SceneGraphAPI::CreateComponent(Leaf, verse::prefab_test_component::StaticClass());

	verse::entity* InnerInstance = nullptr;
	State->InnerPrefab.Reset(CreatePrefabFromRoot(InnerRoot, TEXT("B1InnerPrefab"), InnerInstance));
	if (!TestTrue(TEXT("Inner prefab and its instance are created."), State->InnerPrefab.IsValid() && InnerInstance != nullptr)
		|| !TestTrue(TEXT("Inner instance is parented to the outer root."), UE::SceneGraphAPI::AddEntity(OuterRoot, InnerInstance)))
	{
		return false;
	}
	State->NestedName = InnerInstance->GetFName();

	verse::entity* OuterInstance = nullptr;
	State->OuterPrefab.Reset(CreatePrefabFromRoot(OuterRoot, TEXT("B1OuterPrefab"), OuterInstance));
	if (!TestTrue(TEXT("Outer prefab and its instance are created."), State->OuterPrefab.IsValid() && OuterInstance != nullptr))
	{
		return false;
	}

	// Edit the outer prefab in place, then step into the nested prefab inside its archetype.
	State->Mode.Reset(NewObject<UEntityPrefabEditorMode>(GetTransientPackage()));
	if (!TestTrue(TEXT("Steps into the outer prefab."), State->Mode->StepInto(OuterInstance)))
	{
		return false;
	}
	verse::entity* Nested = FindNestedInOuterArchetype(*State);
	if (!TestNotNull(TEXT("The outer archetype owns the nested prefab instance."), Nested)
		|| !TestTrue(TEXT("Steps into the nested prefab."), State->Mode->StepInto(Nested)))
	{
		return false;
	}

	// Let the visibility processors hide the nested component rows, as they do in the editor at depth 2.
	State->FramesToWait = 3;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (--State->FramesToWait > 0)
		{
			return false;
		}

		int32 Rows = 0;
		int32 Hidden = 0;
		CountComponentRows(FindNestedInOuterArchetype(*State), Rows, Hidden);
		TestEqual(TEXT("Precondition: the nested prefab's two components have rows with visibility columns."), Rows, 2);
		TestEqual(TEXT("Precondition: at depth 2 the nested prefab's component rows are hidden."), Hidden, Rows);

		// What Save does from depth 2: step out of both levels, then the save compiles the outer prefab in the same frame.
		State->Mode->StepOutAll(UEntityPrefabEditorMode::EHandleChanges::Ignore);
		FKismetEditorUtilities::CompileBlueprint(State->OuterPrefab.Get(), EBlueprintCompileOptions::SkipSave);
		State->FramesToWait = 3;
		return true;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (--State->FramesToWait > 0)
		{
			return false;
		}

		int32 Rows = 0;
		int32 Hidden = 0;
		CountComponentRows(FindNestedInOuterArchetype(*State), Rows, Hidden);
		TestEqual(TEXT("The nested prefab's two components still have rows with visibility columns."), Rows, 2);
		TestEqual(TEXT("After saving from depth 2, the nested prefab's component rows in the outer archetype are visible."), Hidden, 0);

		State->Mode.Reset();
		State->TestContext.Reset();
		TArray<UObject*> Assets = { State->OuterPrefab.Get(), State->InnerPrefab.Get() };
		State->OuterPrefab.Reset();
		State->InnerPrefab.Reset();
		ObjectTools::ForceDeleteObjects(Assets, false);
		return true;
	}));

	return true;
}

#endif // WITH_AUTOMATION_WORKER
