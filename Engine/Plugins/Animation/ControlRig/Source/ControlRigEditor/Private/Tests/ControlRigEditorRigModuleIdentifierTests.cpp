// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ControlRigAssetFactory.h"
#include "ControlRigBlueprintFactory.h"
#include "ControlRigBlueprintLegacy.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "EdGraph/NodeSpawners/RigVMEdGraphNodeSpawner.h"
#include "Editor.h"
#include "EditorCategoryUtils.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "RigVMEditorAsset.h"
#include "RigVMEditorModule.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMSchema.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::ControlRigEditor::Tests::RigModuleIdentifier
{
	UPackage* CreateTestPackage(const FString& InSuffix)
	{
		const FString PackageName = FString::Printf(TEXT("/Temp/ControlRigModuleIdentifierTest_%s_%s"), *InSuffix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UPackage* Package = CreatePackage(*PackageName);
		Package->SetFlags(RF_Transient);
		return Package;
	}

	void DiscardTestAsset(UObject* InAsset)
	{
		if (InAsset)
		{
			InAsset->ClearFlags(RF_Public | RF_Standalone);
			InAsset->MarkAsGarbage();
		}
	}

	// Canceling a nested transaction cancels the outer one too, and without the isolation transaction the test would
	// record into the open one, so the tests don't run while the editor has a transaction open.
	bool SkipWhileTransactionActive(FAutomationTestBase& InTest)
	{
		if (GEditor->IsTransactionActive())
		{
			InTest.AddWarning(TEXT("Skipped: an editor transaction is open"));
			return true;
		}
		return false;
	}

	FString GetModuleIdentifierName(UObject* InEditorObject)
	{
		const FControlRigAssetInterfacePtr AssetInterface(InEditorObject);
		return AssetInterface ? AssetInterface->GetRigModuleSettings().Identifier.Name : FString();
	}

	UControlRigRuntimeAsset* CreateIndependentRig(const FName InName, bool bInCreateAsModule)
	{
		UControlRigAssetFactory* Factory = NewObject<UControlRigAssetFactory>();
		Factory->bCreateAsControlRigModule = bInCreateAsModule;
		return Cast<UControlRigRuntimeAsset>(Factory->FactoryCreateNew(UControlRigRuntimeAsset::StaticClass(), CreateTestPackage(InName.ToString()), InName, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	}

	UControlRigBlueprint* CreateLegacyRig(const FName InName, bool bInCreateAsModule)
	{
		UControlRigBlueprintFactory* Factory = NewObject<UControlRigBlueprintFactory>();
		Factory->bCreateAsControlRigModule = bInCreateAsModule;
		return Cast<UControlRigBlueprint>(Factory->FactoryCreateNew(UControlRigBlueprint::StaticClass(), CreateTestPackage(InName.ToString()), InName, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorRigModuleIdentifierIndependentAssetTest,
	"AI.ControlRigEditor.RigModule.IdentifierUsesAssetName.IndependentAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorRigModuleIdentifierIndependentAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::RigModuleIdentifier;

	if (SkipWhileTransactionActive(*this))
	{
		return true;
	}

	// Turn Rig into Module opens its own transaction. Nesting it in one that gets canceled keeps the
	// test out of the editor's undo history and restores any redo history it would have discarded.
	FScopedTransaction IsolationTransaction(INVTEXT("Rig Module Identifier Test"));

	// The editor data of a Blueprint Independent rig lives in a sub-object named <Asset>_EditorOnly,
	// the module identifier has to be the asset's name - it becomes the namespace in modular rigs.
	UControlRigRuntimeAsset* CreatedModule = CreateIndependentRig("CR_IdTestCreated", true);
	UControlRigRuntimeAsset* TurnedModule = CreateIndependentRig("CR_IdTestTurned", false);
	UControlRigRuntimeAsset* DuplicatedModule = nullptr;
	ON_SCOPE_EXIT
	{
		DiscardTestAsset(CreatedModule);
		DiscardTestAsset(TurnedModule);
		DiscardTestAsset(DuplicatedModule);
		IsolationTransaction.Cancel();
	};

	if (!TestNotNull(TEXT("Created the module asset"), CreatedModule) || !TestNotNull(TEXT("Created the rig asset"), TurnedModule))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Module asset has editor data"), CreatedModule->GetEditorOnlyData()) || !TestNotNull(TEXT("Rig asset has editor data"), TurnedModule->GetEditorOnlyData()))
	{
		return false;
	}
	TestEqual(TEXT("Editor data is the _EditorOnly sub-object"), CreatedModule->GetEditorOnlyData()->GetName(), FString(TEXT("CR_IdTestCreated_EditorOnly")));

	// Editor labels such as the breadcrumb and the debug object list show this name
	TestEqual(TEXT("Asset object name"), FRigVMEditorAssetInterfacePtr(CreatedModule->GetEditorOnlyData())->GetAssetObjectName(), FString(TEXT("CR_IdTestCreated")));
	if (const IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(CreatedModule->GetEditorOnlyData()))
	{
		TestEqual(TEXT("Client host asset name"), ClientHost->GetAssetName(), FString(TEXT("CR_IdTestCreated")));
	}
	else
	{
		AddError(TEXT("Editor data is not a RigVM client host"));
	}
	if (const URigVMController* Controller = FRigVMEditorAssetInterfacePtr(CreatedModule->GetEditorOnlyData())->GetController())
	{
		TestEqual(TEXT("Python Log page title"), Controller->GetSchema()->GetGraphOuterName(Controller->GetGraph()), FString(TEXT("CR_IdTestCreated")));
	}
	else
	{
		AddError(TEXT("Editor data has no default controller"));
	}

	TestEqual(TEXT("Factory created module identifier"), GetModuleIdentifierName(CreatedModule->GetEditorOnlyData()), FString(TEXT("CR_IdTestCreated")));

	const FControlRigAssetInterfacePtr TurnedInterface(TurnedModule->GetEditorOnlyData());
	FString ErrorMessage;
	TestTrue(TEXT("Turn Rig into Module succeeds"), TurnedInterface->TurnIntoControlRigModule(true, &ErrorMessage));
	TestEqual(TEXT("Turn Rig into Module error message"), ErrorMessage, FString());
	TestEqual(TEXT("Turn Rig into Module identifier"), GetModuleIdentifierName(TurnedModule->GetEditorOnlyData()), FString(TEXT("CR_IdTestTurned")));

	DuplicatedModule = DuplicateObject<UControlRigRuntimeAsset>(CreatedModule, CreateTestPackage(TEXT("CR_IdTestDuplicated")), "CR_IdTestDuplicated");
	if (TestNotNull(TEXT("Duplicated the module asset"), DuplicatedModule) && TestNotNull(TEXT("Duplicated module has editor data"), DuplicatedModule->GetEditorOnlyData()))
	{
		TestEqual(TEXT("Duplicated module identifier"), GetModuleIdentifierName(DuplicatedModule->GetEditorOnlyData()), FString(TEXT("CR_IdTestDuplicated")));
	}

	TestTrue(TEXT("Renamed the module asset"), TurnedModule->Rename(TEXT("CR_IdTestRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional));
	TestEqual(TEXT("Renamed module identifier"), GetModuleIdentifierName(TurnedModule->GetEditorOnlyData()), FString(TEXT("CR_IdTestRenamed")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorRigModuleIdentifierBlueprintTest,
	"AI.ControlRigEditor.RigModule.IdentifierUsesAssetName.Blueprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorRigModuleIdentifierBlueprintTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::RigModuleIdentifier;

	if (SkipWhileTransactionActive(*this))
	{
		return true;
	}

	// Turn Rig into Module opens its own transaction. Nesting it in one that gets canceled keeps the
	// test out of the editor's undo history and restores any redo history it would have discarded.
	FScopedTransaction IsolationTransaction(INVTEXT("Rig Module Identifier Test"));

	UControlRigBlueprint* CreatedModule = CreateLegacyRig("CRB_IdTestCreated", true);
	UControlRigBlueprint* TurnedModule = CreateLegacyRig("CRB_IdTestTurned", false);
	UControlRigBlueprint* DuplicatedModule = nullptr;
	ON_SCOPE_EXIT
	{
		DiscardTestAsset(CreatedModule);
		DiscardTestAsset(TurnedModule);
		DiscardTestAsset(DuplicatedModule);
		IsolationTransaction.Cancel();
	};

	if (!TestNotNull(TEXT("Created the module blueprint"), CreatedModule) || !TestNotNull(TEXT("Created the rig blueprint"), TurnedModule))
	{
		return false;
	}

	TestEqual(TEXT("Asset object name"), FRigVMEditorAssetInterfacePtr(CreatedModule)->GetAssetObjectName(), FString(TEXT("CRB_IdTestCreated")));
	TestEqual(TEXT("Factory created module identifier"), GetModuleIdentifierName(CreatedModule), FString(TEXT("CRB_IdTestCreated")));

	FString ErrorMessage;
	TestTrue(TEXT("Turn Rig into Module succeeds"), FControlRigAssetInterfacePtr(TurnedModule)->TurnIntoControlRigModule(true, &ErrorMessage));
	TestEqual(TEXT("Turn Rig into Module error message"), ErrorMessage, FString());
	TestEqual(TEXT("Turn Rig into Module identifier"), GetModuleIdentifierName(TurnedModule), FString(TEXT("CRB_IdTestTurned")));

	DuplicatedModule = DuplicateObject<UControlRigBlueprint>(CreatedModule, CreateTestPackage(TEXT("CRB_IdTestDuplicated")), "CRB_IdTestDuplicated");
	if (TestNotNull(TEXT("Duplicated the module blueprint"), DuplicatedModule))
	{
		TestEqual(TEXT("Duplicated module identifier"), GetModuleIdentifierName(DuplicatedModule), FString(TEXT("CRB_IdTestDuplicated")));
	}

	TestTrue(TEXT("Renamed the module blueprint"), TurnedModule->Rename(TEXT("CRB_IdTestRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional));
	TestEqual(TEXT("Renamed module identifier"), GetModuleIdentifierName(TurnedModule), FString(TEXT("CRB_IdTestRenamed")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorVariableCategoryInstanceActionsTest,
	"AI.ControlRigEditor.VariableCategory.InstanceActionsUseAssetName.IndependentAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorVariableCategoryInstanceActionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::RigModuleIdentifier;

	// The editor only offers variable actions for its expected asset class, which is the legacy Blueprint when this is off
	if (!CVarRigVMBlueprintIndependentAssets.GetValueOnGameThread())
	{
		AddInfo(TEXT("Skipped: RigVM.BlueprintIndependentAssets is disabled"));
		return true;
	}

	if (SkipWhileTransactionActive(*this))
	{
		return true;
	}

	FScopedTransaction IsolationTransaction(INVTEXT("Variable Category Test"));

	// A category equal to the asset's name is the legacy default category. The variable details only
	// refuse the asset's name, so the action menu has to treat <Asset>_EditorOnly as a custom category.
	UControlRigRuntimeAsset* Rig = CreateIndependentRig("CR_CategoryTest", false);
	ON_SCOPE_EXIT
	{
		DiscardTestAsset(Rig);
		IsolationTransaction.Cancel();
	};

	if (!TestNotNull(TEXT("Created the rig asset"), Rig) || !TestNotNull(TEXT("Rig asset has editor data"), Rig->GetEditorOnlyData()))
	{
		return false;
	}

	const FRigVMEditorAssetInterfacePtr Interface(Rig->GetEditorOnlyData());
	const FName CustomVariable = Interface->AddMemberVariable("CustomCategoryVar", TEXT("float"));
	const FName DefaultVariable = Interface->AddMemberVariable("DefaultCategoryVar", TEXT("float"));
	if (!TestFalse(TEXT("Added the custom category variable"), CustomVariable.IsNone()) || !TestFalse(TEXT("Added the default category variable"), DefaultVariable.IsNone()))
	{
		return false;
	}
	TestTrue(TEXT("Set the custom category"), Interface->SetVariableCategory(CustomVariable, TEXT("CR_CategoryTest_EditorOnly")));
	TestTrue(TEXT("Set the default category"), Interface->SetVariableCategory(DefaultVariable, TEXT("CR_CategoryTest")));

	TArray<TSharedRef<URigVMEdGraphNodeSpawner>> Spawners;
	Interface->GetEditorModule()->GetInstanceActions(Interface, Spawners);

	const FString CustomCategory = FEditorCategoryUtils::BuildCategoryString(FCommonEditorCategory::Variables, INVTEXT("CR_CategoryTest_EditorOnly")).ToString();
	const FString DefaultCategory = FEditorCategoryUtils::BuildCategoryString(FCommonEditorCategory::Variables, FText::GetEmpty()).ToString();
	const FString GetCustomMenuName = TEXT("Get ") + CustomVariable.ToString();
	const FString SetCustomMenuName = TEXT("Set ") + CustomVariable.ToString();
	const FString GetDefaultMenuName = TEXT("Get ") + DefaultVariable.ToString();
	const FString SetDefaultMenuName = TEXT("Set ") + DefaultVariable.ToString();
	int32 NumCustomActions = 0;
	int32 NumDefaultActions = 0;
	for (const TSharedRef<URigVMEdGraphNodeSpawner>& Spawner : Spawners)
	{
		const FString MenuName = Spawner->GetMenuName().ToString();
		if (MenuName == GetCustomMenuName || MenuName == SetCustomMenuName)
		{
			++NumCustomActions;
			TestEqual(TEXT("Custom category variable action category"), Spawner->GetMenuCategory().ToString(), CustomCategory);
		}
		else if (MenuName == GetDefaultMenuName || MenuName == SetDefaultMenuName)
		{
			++NumDefaultActions;
			TestEqual(TEXT("Asset name category variable action category"), Spawner->GetMenuCategory().ToString(), DefaultCategory);
		}
	}
	TestEqual(TEXT("Get and set actions for the custom category variable"), NumCustomActions, 2);
	TestEqual(TEXT("Get and set actions for the default category variable"), NumDefaultActions, 2);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
