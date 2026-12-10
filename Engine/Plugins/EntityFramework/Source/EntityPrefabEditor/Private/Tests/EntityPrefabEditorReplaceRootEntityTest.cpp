// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityPrefabToolkit.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenuSection.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityPrefabEditor::Tests
{
	// Creates a prefab in memory; it is never saved.
	static UEntityPrefab* CreateScratchPrefab(FAutomationTestBase& Test)
	{
		const FString Name = FString::Printf(TEXT("PrefabEditorReplaceRootTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		const FString PackageName = FString::Printf(TEXT("/Game/PrefabEditorReplaceRootTest/%s"), *Name);
		FText Error;
		UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(verse::entity::StaticClass(), Name, PackageName, &Error);
		Test.TestTrue(FString::Printf(TEXT("Created prefab '%s' (%s)"), *PackageName, *Error.ToString()), Prefab && Prefab->GeneratedClass);
		return Prefab && Prefab->GeneratedClass ? Prefab : nullptr;
	}

	static bool IsReplaceWithPrefabOffered(TNotNull<verse::entity*> Entity)
	{
		FToolMenuSection Section;
		TArray<TNotNull<verse::entity*>> Selection;
		Selection.Add(Entity);
		UE::SceneGraphEditorUIUtil::AddReplaceEntitySubMenu(Section, Selection);
		return Section.FindEntry(TEXT("ReplaceEntityMenu")) != nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityPrefabEditorReplaceRootEntityTest, "Editor.EntityFramework.PrefabEditor.ReplaceWithPrefabKeepsRootEntity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEntityPrefabEditorReplaceRootEntityTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityPrefabEditor::Tests;

	UEntityPrefab* Edited = CreateScratchPrefab(*this);
	UEntityPrefab* Replacement = CreateScratchPrefab(*this);
	if (!Edited || !Replacement)
	{
		return false;
	}

	UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	AssetEditors->OpenEditorForAsset(Edited);
	IAssetEditorInstance* EditorInstance = AssetEditors->FindEditorForAsset(Edited, /*bFocusIfOpen*/ false);
	// Null checks are in the branch conditions, not only inside TestTrue, so static analysis sees the pointers are valid afterward.
	if (!EditorInstance || EditorInstance->GetEditorName() != FName(TEXT("EntityPrefabToolkit")))
	{
		AddError(TEXT("The Prefab Editor did not open"));
		return false;
	}
	FEntityPrefabToolkit* Toolkit = static_cast<FEntityPrefabToolkit*>(EditorInstance);

	// The root entity is the prefab's class default object, placed in the editor's preview world.
	verse::entity* Root = Toolkit->GetRootEntity();
	if (!Root || !Root->GetParentNative())
	{
		AddError(TEXT("The root entity is not in the preview world"));
		AssetEditors->CloseAllEditorsForAsset(Edited);
		return false;
	}

	verse::entity* Child = nullptr;
	{
		FScopedTransaction Transaction(FText::FromString(TEXT("Add Entity")));
		Child = UE::SceneGraphEditorUtil::CreateChildEntityOfClass(Root, verse::entity::StaticClass());
	}
	if (!Child)
	{
		AddError(TEXT("Could not add a child entity to the root entity"));
		AssetEditors->CloseAllEditorsForAsset(Edited);
		return false;
	}

	TestFalse(TEXT("Replace With Prefab is not offered on the root entity"), IsReplaceWithPrefabOffered(Root));
	TestTrue(TEXT("Replace With Prefab is offered on a child entity"), IsReplaceWithPrefabOffered(Child));

	// Replacing the root would take the class default object out of the preview world, and the preview world is not
	// transacted, so undo could not bring it back.
	AddExpectedMessagePlain(TEXT("is a prefab's root entity"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FScopedTransaction Transaction(FText::FromString(TEXT("Replace Entities")));
		const TValueOrError<TNotNull<verse::entity*>, FText> Result = UE::SceneGraphEditorUtil::ReplaceEntity(Root, TSubclassOf<verse::entity>(Replacement->GeneratedClass.Get()));
		TestTrue(TEXT("ReplaceEntity refuses the root entity"), Result.HasError());
		Transaction.Cancel();
	}
	TestSamePtr(TEXT("The root entity is unchanged"), Toolkit->GetRootEntity(), Root);
	TestNotNull(TEXT("The root entity is still in the preview world"), Root->GetParentNative());

	// Closing the editor takes the root entity out of the preview world, which requires it to still be there.
	AssetEditors->CloseAllEditorsForAsset(Edited);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
