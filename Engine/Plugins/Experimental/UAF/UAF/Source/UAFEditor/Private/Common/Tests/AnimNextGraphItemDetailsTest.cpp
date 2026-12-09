// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/AnimNextGraphItemDetails.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimNextAssetWorkspaceAssetUserData.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Entries/AnimNextEventGraphEntry.h"
#include "Misc/ScopeExit.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "Module/AnimNextModule_EditorData.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "RigVMCore/RigVM.h"
#include "RigVMFunctions/Execution/RigVMFunction_UserDefinedEvent.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "UAFCompilationScope.h"
#include "UObject/UObjectGlobals.h"
#include "UncookedOnlyUtils.h"
#include "WorkspaceAssetRegistryInfo.h"

namespace UE::UAF::Editor
{

// UE-408093: the workspace outliner rename of an event graph must refuse a name that is empty or None
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimNextGraphItemDetailsRenameEmptyNameTest, "Animation.UAF.Editor.GraphItemDetails.RenameEmptyName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimNextGraphItemDetailsRenameEmptyNameTest::RunTest(const FString& InParameters)
{
	// A unique name keeps a second run in the same session from building over a system that garbage collection has not freed yet.
	const FName SystemName = MakeUniqueObjectName(GetTransientPackage(), UUAFSystem::StaticClass(), TEXT("TestGraphItemDetailsSystem"));
	UFactory* Factory = NewObject<UUAFSystemFactory>(GetTransientPackage());
	UUAFSystem* System = Cast<UUAFSystem>(Factory->FactoryCreateNew(UUAFSystem::StaticClass(), GetTransientPackage(), SystemName, RF_Transient, nullptr, nullptr, NAME_None));
	if (!TestNotNull(TEXT("Created UAF System"), System))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		System->MarkAsGarbage();
	};

	UUAFRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(System);
	if (!TestNotNull(TEXT("System has editor data"), EditorData))
	{
		return false;
	}

	const FName GraphName = UUAFSystem_EditorData::DefaultEventGraphName;
	UUAFRigVMAssetEntry* EventGraphEntry = Cast<UAnimNextEventGraphEntry>(EditorData->FindEntry(GraphName));
	if (!TestNotNull(TEXT("System has a default event graph"), EventGraphEntry))
	{
		return false;
	}

	// Build the same export the outliner builds for a graph entry (see FUtils::GetAssetWorkspaceExports)
	const FWorkspaceOutlinerItemExport AssetExport(System->GetFName(), FSoftObjectPath(System));
	FWorkspaceOutlinerItemExport GraphExport(EventGraphEntry->GetEntryName(), AssetExport);
	GraphExport.GetData().InitializeAsScriptStruct(FAnimNextGraphOutlinerData::StaticStruct());
	GraphExport.GetData().GetMutable<FAnimNextGraphOutlinerData>().SoftEntryPtr = EventGraphEntry;

	const FAnimNextGraphItemDetails ItemDetails;
	TestTrue(TEXT("Graph item can be renamed"), ItemDetails.CanRename(GraphExport));

	// Control: a valid unused name is accepted
	{
		FText ErrorMessage;
		TestTrue(TEXT("ValidateName accepts an unused valid name"), ItemDetails.ValidateName(GraphExport, FText::FromString(TEXT("RenamedEventGraph")), ErrorMessage));
	}

	// The outliner text block calls ValidateName on commit and renames only if it returns true
	FText EmptyNameErrorMessage;
	TestFalse(TEXT("ValidateName rejects an empty name"), ItemDetails.ValidateName(GraphExport, FText::GetEmpty(), EmptyNameErrorMessage));
	TestFalse(TEXT("ValidateName gives a message for an empty name"), EmptyNameErrorMessage.IsEmpty());

	{
		FText ErrorMessage;
		TestFalse(TEXT("ValidateName rejects a whitespace name"), ItemDetails.ValidateName(GraphExport, FText::FromString(TEXT("   ")), ErrorMessage));
		TestFalse(TEXT("ValidateName gives a message for a whitespace name"), ErrorMessage.IsEmpty());
	}

	{
		FText ErrorMessage;
		TestFalse(TEXT("ValidateName rejects None"), ItemDetails.ValidateName(GraphExport, FText::FromName(NAME_None), ErrorMessage));
		TestFalse(TEXT("ValidateName gives a message for None"), ErrorMessage.IsEmpty());
		TestFalse(TEXT("A typed None is not reported as an empty name"), ErrorMessage.EqualTo(EmptyNameErrorMessage));
	}

	// A direct rename to an empty name must not rename the graph to None
	ItemDetails.Rename(GraphExport, FText::GetEmpty());
	TestEqual(TEXT("Graph keeps its name after an empty rename"), EventGraphEntry->GetEntryName(), GraphName);
	TestTrue(TEXT("Graph is still found by its name after an empty rename"), EditorData->FindEntry(GraphName) == EventGraphEntry);

	return true;
}

// UE-410501: the workspace outliner rename of a custom event graph must rename its event node, so the compiled entry follows the new name
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimNextGraphItemDetailsRenameCustomEventTest, "Animation.UAF.Editor.GraphItemDetails.RenameCustomEvent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimNextGraphItemDetailsRenameCustomEventTest::RunTest(const FString& InParameters)
{
	const FName SystemName = MakeUniqueObjectName(GetTransientPackage(), UUAFSystem::StaticClass(), TEXT("TestGraphItemDetailsRenameEventSystem"));
	UFactory* Factory = NewObject<UUAFSystemFactory>(GetTransientPackage());
	UUAFSystem* System = Cast<UUAFSystem>(Factory->FactoryCreateNew(UUAFSystem::StaticClass(), GetTransientPackage(), SystemName, RF_Transient, nullptr, nullptr, NAME_None));
	if (!TestNotNull(TEXT("Created UAF System"), System))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		System->MarkAsGarbage();
	};

	UUAFRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(System);
	if (!TestNotNull(TEXT("System has editor data"), EditorData))
	{
		return false;
	}

	const FName OldName(TEXT("Foo"));
	const FName NewName(TEXT("Jump"));
	UUAFRigVMAssetEntry* EventGraphEntry = EditorData->AddEventGraph(OldName, FRigVMFunction_UserDefinedEvent::StaticStruct(), /*bSetupUndoRedo=*/false);
	if (!TestNotNull(TEXT("Added a custom event graph"), EventGraphEntry))
	{
		return false;
	}

	auto FindEventNamePin = [](const UUAFRigVMAssetEntry* InEntry) -> URigVMPin*
	{
		for (URigVMNode* Node : CastChecked<IUAFRigVMGraphInterface>(InEntry)->GetRigVMGraph()->GetNodes())
		{
			const URigVMUnitNode* UnitNode = Cast<URigVMUnitNode>(Node);
			if (UnitNode != nullptr && UnitNode->GetScriptStruct() == FRigVMFunction_UserDefinedEvent::StaticStruct())
			{
				return UnitNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigVMFunction_UserDefinedEvent, EventName));
			}
		}
		return nullptr;
	};

	URigVMPin* EventNamePin = FindEventNamePin(EventGraphEntry);
	if (!TestNotNull(TEXT("Custom event graph has an event name pin"), EventNamePin))
	{
		return false;
	}
	TestEqual(TEXT("Event node is named after the new graph"), EventNamePin->GetDefaultValue(), OldName.ToString());

	// Build the same export the outliner builds for a graph entry (see FUtils::GetAssetWorkspaceExports)
	const FWorkspaceOutlinerItemExport AssetExport(System->GetFName(), FSoftObjectPath(System));
	FWorkspaceOutlinerItemExport GraphExport(EventGraphEntry->GetEntryName(), AssetExport);
	GraphExport.GetData().InitializeAsScriptStruct(FAnimNextGraphOutlinerData::StaticStruct());
	GraphExport.GetData().GetMutable<FAnimNextGraphOutlinerData>().SoftEntryPtr = EventGraphEntry;

	const FAnimNextGraphItemDetails ItemDetails;
	ItemDetails.Rename(GraphExport, FText::FromName(NewName));

	TestEqual(TEXT("Graph is renamed"), EventGraphEntry->GetEntryName(), NewName);
	TestEqual(TEXT("Event node follows the graph rename"), EventNamePin->GetDefaultValue(), NewName.ToString());

	UncookedOnly::Compilation::RequestAssetCompilation(System);
	TestTrue(TEXT("Compiled VM has an entry for the new name"), System->GetVM()->ContainsEntry(NewName));
	TestFalse(TEXT("Compiled VM has no entry for the old name"), System->GetVM()->ContainsEntry(OldName));

	// The default graph's PrePhysics event is not named after its graph and must keep its name
	UUAFRigVMAssetEntry* DefaultGraphEntry = Cast<UAnimNextEventGraphEntry>(EditorData->FindEntry(UUAFSystem_EditorData::DefaultEventGraphName));
	if (TestNotNull(TEXT("System has a default event graph"), DefaultGraphEntry))
	{
		DefaultGraphEntry->SetEntryName(TEXT("RenamedEventGraph"), /*bSetupUndoRedo=*/false);
		bool bFoundPrePhysics = false;
		for (URigVMNode* Node : CastChecked<IUAFRigVMGraphInterface>(DefaultGraphEntry)->GetRigVMGraph()->GetNodes())
		{
			const URigVMUnitNode* UnitNode = Cast<URigVMUnitNode>(Node);
			if (UnitNode != nullptr && UnitNode->GetScriptStruct() == FRigUnit_AnimNextPrePhysicsEvent::StaticStruct())
			{
				bFoundPrePhysics = true;
				const URigVMPin* NamePin = UnitNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextUserEvent, Name));
				TestTrue(TEXT("PrePhysics event keeps its name"), NamePin != nullptr && NamePin->GetDefaultValue() == FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName.Resolve().ToString());
			}
		}
		TestTrue(TEXT("Default event graph has a PrePhysics event"), bFoundPrePhysics);
	}

	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
