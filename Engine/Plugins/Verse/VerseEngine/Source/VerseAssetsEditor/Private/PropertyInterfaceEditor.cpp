// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceEditor.h"

#include "BlueprintEditorTabs.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PropertyInterfaceEditorApplicationMode.h"
#include "PropertyInterfaceEditorApplicationModes.h"
#include "PropertyInterfaceBlueprint.h"
#include "ScopedTransaction.h"
#include "SPositiveActionButton.h"
#include "Styling/ToolBarStyle.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "FPropertyInterfaceEditor"

/////////////////////////////////////////////////////
// FPropertyInterfaceEditor

FPropertyInterfaceEditor::FPropertyInterfaceEditor()
{
	// todo: Do we need to register a callback for when properties are changed?
}

FPropertyInterfaceEditor::~FPropertyInterfaceEditor()
{
	// NOTE: Any tabs that we still have hanging out when destroyed will be cleaned up by FBaseToolkit's destructor
}

void FPropertyInterfaceEditor::InitPropertyInterfaceEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, const TArray<UBlueprint*>& InBlueprints, bool bShouldOpenInDefaultsMode)
{
	InitBlueprintEditor(Mode, InitToolkitHost, InBlueprints, bShouldOpenInDefaultsMode);
	LastSelectedPinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
}

FName FPropertyInterfaceEditor::GetToolkitFName() const
{
	return FName("PropertyInterfaceEditor");
}

FText FPropertyInterfaceEditor::GetBaseToolkitName() const
{
	return LOCTEXT("PropertyInterfaceEditorAppLabel", "Property Interface Editor");
}

FText FPropertyInterfaceEditor::GetToolkitToolTipText() const
{
	const UObject* EditingObject = GetEditingObject();

	check (EditingObject != NULL);

	return FAssetEditorToolkit::GetToolTipTextForObject(EditingObject);
}

FString FPropertyInterfaceEditor::GetWorldCentricTabPrefix() const
{
	return TEXT("PropertyInterfaceEditor");
}

FLinearColor FPropertyInterfaceEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor::White;
}

UPropertyInterfaceBlueprint* FPropertyInterfaceEditor::GetPropertyInterfaceBlueprintObj() const
{
	return Cast<UPropertyInterfaceBlueprint>(GetBlueprintObj());
}

UBlueprint* FPropertyInterfaceEditor::GetBlueprintObj() const
{
	const TArray<UObject*>& EditingObjs = GetEditingObjects();
	for (int32 i = 0; i < EditingObjs.Num(); ++i)
	{
		if (EditingObjs[i]->IsA<UPropertyInterfaceBlueprint>()) 
		{ 
			return (UBlueprint*)EditingObjs[i]; 
		}
	}
	return nullptr;
}

FString FPropertyInterfaceEditor::GetDocumentationLink() const
{
	return FBlueprintEditor::GetDocumentationLink(); // todo: point this at the correct documentation
}

void FPropertyInterfaceEditor::RegisterApplicationModes(const TArray<UBlueprint*>& InBlueprints, bool bShouldOpenInDefaultsMode, bool bNewlyCreated/* = false*/)
{
	if (InBlueprints.Num() == 1)
	{
		TSharedPtr<FPropertyInterfaceEditor> ThisPtr(SharedThis(this));

		// Create the modes and activate one (which will populate with a real layout)
		TArray< TSharedRef<FApplicationMode> > TempModeList;
		TempModeList.Add(MakeShared<FPropertyInterfaceEditorApplicationMode>(ThisPtr));

		for (TSharedRef<FApplicationMode>& AppMode : TempModeList)
		{
			AddApplicationMode(AppMode->GetModeName(), AppMode);
		}

		SetCurrentMode(FPropertyInterfaceEditorApplicationModes::VariableEditionMode);

		//Prevents the BP menu overlay (displaying the "Parent class" section) to be displayed.
		SetMenuOverlay(SNullWidget::NullWidget);
	}
}

void FPropertyInterfaceEditor::SetLastSelectedPinType(FEdGraphPinType PinType)
{
	LastSelectedPinType = PinType;
}

void FPropertyInterfaceEditor::FillToolbar(FToolBarBuilder& ToolbarBuilder)
{
	const FToolBarStyle& ToolBarStyle = ToolbarBuilder.GetStyleSet()->GetWidgetStyle<FToolBarStyle>(ToolbarBuilder.GetStyleName());

	ToolbarBuilder.BeginSection("PropertyInterface");

	ToolbarBuilder.AddWidget(
		SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Fill)
		.Padding(ToolBarStyle.ButtonPadding)
		[
			SNew(SPositiveActionButton)
				.Text(LOCTEXT("AddPropertyInterfaceVariable", "Add Variable"))
				.ToolTipText(LOCTEXT("AddPropertyInterfaceVariableTooltip", "Adds a new member variable to the end of this object"))
				.OnClicked(this, &FPropertyInterfaceEditor::OnAddNewField)
		]);

	ToolbarBuilder.EndSection();
}

FReply FPropertyInterfaceEditor::OnAddNewField()
{
	if (UPropertyInterfaceBlueprint* PropertyInterface = GetPropertyInterfaceBlueprintObj())
	{
		const FScopedTransaction Transaction(LOCTEXT("AddVariable", "Add Variable"));

		const FName VarName = FBlueprintEditorUtils::FindUniqueKismetName(PropertyInterface, TEXT("NewVar"));
		bool bSuccess = FBlueprintEditorUtils::AddMemberVariable(PropertyInterface, VarName, LastSelectedPinType);//TODOYO , const FString & DefaultValue/* = FString()*/)
		if (!bSuccess)
		{
//			LogSimpleMessage(LOCTEXT("AddVariable_Error", "Adding new variable failed."));
		}
		else
		{
			FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterface, VarName, nullptr, FBlueprintMetadata::MD_FieldNotify, TEXT(""));
			FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterface, VarName, nullptr, FBlueprintMetadata::MD_DisplayName, VarName.ToString());
			FBlueprintEditorUtils::SetBlueprintPropertyReadOnlyFlag(PropertyInterface, VarName, true);
			const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, VarName);
			if (VarIndex != INDEX_NONE)
			{
				PropertyInterface->NewVariables[VarIndex].PropertyFlags |= (CPF_Edit | CPF_Transient | CPF_BlueprintReadOnly | CPF_BlueprintVisible);
			}

			//TODOYO: put focus on name to allow direct editing of it
				// Ensure the member variables tab is topmost so the user can edit the newly-added variable
				//InvokeTab(MemberVariablesTabId);
				//bp editor way of doing it =>	RenameNewlyAddedAction(VarName);
				//From			void FWidgetBlueprintEditor::Compile()
				//				DestroyPreview();

			FBlueprintEditor::Compile(); //TODOYO: do that in an OnEditableObjectChanged method
		}
	}

	return FReply::Handled();
}


#undef LOCTEXT_NAMESPACE
