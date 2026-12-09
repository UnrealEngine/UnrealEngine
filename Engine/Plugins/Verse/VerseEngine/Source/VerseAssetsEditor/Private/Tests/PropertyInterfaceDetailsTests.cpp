// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "EdGraphSchema_K2.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDetails.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

class FPropertyInterfaceEditor;

namespace UE::VerseAssetsEditor::Tests
{
	struct FPropertyInterfaceDetailsTestState
	{
		TStrongObjectPtr<UPropertyInterfaceBlueprint> PropertyInterface;
		TSharedPtr<IPropertyRowGenerator> RowGenerator;
	};

	static void CollectNodeNames(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, TArray<FName>& OutNames)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			OutNames.Add(Node->GetNodeName());

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, true);
			CollectNodeNames(Children, OutNames);
		}
	}

	static bool HasRowNamed(const FPropertyInterfaceDetailsTestState& State, FName RowName)
	{
		TArray<FName> Names;
		CollectNodeNames(State.RowGenerator->GetRootTreeNodes(), Names);
		return Names.Contains(RowName);
	}

	static FEdGraphPinType MakeBoolPinType()
	{
		FEdGraphPinType PinType;
		PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
		return PinType;
	}
}

/**
 * The variable list of the Property Interface editor must follow variable edits made while it is open,
 * without reopening the asset or going through undo/redo.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyInterfaceDetailsRefreshOnVariableChangeTest,
	"System.Verse.Assets.PropertyInterface.Details.RefreshOnVariableChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyInterfaceDetailsRefreshOnVariableChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssetsEditor::Tests;

	const FName AddedName(TEXT("RefreshTestAdded"));
	const FName RenameSourceName(TEXT("RefreshTestRenameSource"));
	const FName RenamedName(TEXT("RefreshTestRenamed"));
	const FName RemovedName(TEXT("RefreshTestRemoved"));
	const float RefreshTimeoutSeconds = 2.0f;

	TSharedRef<FPropertyInterfaceDetailsTestState> State = MakeShared<FPropertyInterfaceDetailsTestState>();
	State->PropertyInterface.Reset(CastChecked<UPropertyInterfaceBlueprint>(FKismetEditorUtilities::CreateBlueprint(
		UPropertyInterface::StaticClass(),
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UPropertyInterfaceBlueprint::StaticClass(), FName(TEXT("PropertyInterfaceDetailsTest"))),
		EBlueprintType::BPTYPE_Normal,
		UPropertyInterfaceBlueprint::StaticClass(),
		UPropertyInterfaceGeneratedClass::StaticClass())));

	// The rename and remove targets exist before the rows are generated, so each check fails on its own when the list does not refresh.
	UPropertyInterfaceBlueprint* PropertyInterface = State->PropertyInterface.Get();
	if (!TestTrue(TEXT("Rename source added"), FBlueprintEditorUtils::AddMemberVariable(PropertyInterface, RenameSourceName, MakeBoolPinType()))
		|| !TestTrue(TEXT("Removed variable added"), FBlueprintEditorUtils::AddMemberVariable(PropertyInterface, RemovedName, MakeBoolPinType())))
	{
		return false;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	State->RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	State->RowGenerator->RegisterInstancedCustomPropertyLayout(UPropertyInterfaceBlueprint::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(
			&UE::PropertyInterface::Private::FPropertyInterfaceDetails::MakeInstance,
			TWeakPtr<FPropertyInterfaceEditor>()));
	State->RowGenerator->SetObjects({ PropertyInterface });

	if (!TestTrue(TEXT("Rows exist for the variables present when the list is generated"),
			HasRowNamed(*State, RenameSourceName) && HasRowNamed(*State, RemovedName)))
	{
		return false;
	}

	// Generating a row can fix up its pin flags and queue a rebuild; let it run so only the add below can create the new row.
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, State, AddedName]()
	{
		if (TestFalse(TEXT("No row before the variable is added"), HasRowNamed(*State, AddedName)))
		{
			TestTrue(TEXT("Variable added"), FBlueprintEditorUtils::AddMemberVariable(State->PropertyInterface.Get(), AddedName, MakeBoolPinType()));
		}
	}, RefreshTimeoutSeconds));

	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand(
		[State, AddedName]() { return HasRowNamed(*State, AddedName); },
		[this]() { AddError(TEXT("The added variable has no row until the editor is reopened")); return true; },
		RefreshTimeoutSeconds));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State, RenameSourceName, RenamedName]()
	{
		FBlueprintEditorUtils::RenameMemberVariable(State->PropertyInterface.Get(), RenameSourceName, RenamedName);
		return true;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand(
		[State, RenameSourceName, RenamedName]() { return HasRowNamed(*State, RenamedName) && !HasRowNamed(*State, RenameSourceName); },
		[this]() { AddError(TEXT("The renamed variable row keeps its old name until the editor is reopened")); return true; },
		RefreshTimeoutSeconds));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State, RemovedName]()
	{
		FBlueprintEditorUtils::RemoveMemberVariable(State->PropertyInterface.Get(), RemovedName);
		return true;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand(
		[State, RemovedName]() { return !HasRowNamed(*State, RemovedName); },
		[this]() { AddError(TEXT("The removed variable keeps its row until the editor is reopened")); return true; },
		RefreshTimeoutSeconds));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]()
	{
		State->RowGenerator.Reset();
		State->PropertyInterface.Reset();
		return true;
	}));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
