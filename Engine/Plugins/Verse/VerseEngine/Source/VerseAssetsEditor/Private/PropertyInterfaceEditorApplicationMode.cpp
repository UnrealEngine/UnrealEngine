// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceEditorApplicationMode.h"
#include "PropertyInterfaceEditorApplicationModes.h"

#include "DefaultValuesTabSummoner.h"
#include "VariableEditionTabSummoner.h"


#define LOCTEXT_NAMESPACE "EditionDataObjectEditorApplicationMode"

/////////////////////////////////////////////////////
// FPropertyInterfaceEditorApplicationMode

FPropertyInterfaceEditorApplicationMode::FPropertyInterfaceEditorApplicationMode(TSharedPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor)
	: FBlueprintEditorApplicationMode(InPropertyInterfaceEditor, FPropertyInterfaceEditorApplicationModes::VariableEditionMode, FPropertyInterfaceEditorApplicationModes::GetLocalizedMode, false, false)
	, MyPropertyInterfaceEditor(InPropertyInterfaceEditor)
{
	// Override the default created category here since "Designer Editor" sounds awkward
	WorkspaceMenuCategory = FWorkspaceItem::NewGroup(LOCTEXT("WorkspaceMenu_PropertyInterface", "Property Interface Editor"));

	TSharedRef<FTabManager::FArea> MainArea = FTabManager::NewPrimaryArea();
	MainArea->Split
	(
		FTabManager::NewSplitter()
		->SetOrientation(Orient_Horizontal)
		->Split
		(
			FTabManager::NewStack()
			->SetSizeCoefficient(1.0f/2.0f)
			->AddTab(FVariableEditionTabSummoner::TabID, ETabState::OpenedTab)
		)
		->Split
		(
			FTabManager::NewStack()
			->SetSizeCoefficient(1.0f/2.0f)
			->AddTab(FDefaultValuesTabSummoner::TabID, ETabState::OpenedTab)
		)
	);
	TabLayout = FTabManager::NewLayout("PropertyInterfaceEditor_Layout_v1_0")->AddArea(MainArea);

	TabFactories.RegisterFactory(MakeShareable(new FVariableEditionTabSummoner(InPropertyInterfaceEditor)));
	TabFactories.RegisterFactory(MakeShareable(new FDefaultValuesTabSummoner(InPropertyInterfaceEditor)));

	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension("Asset",
		EExtensionHook::After,
		InPropertyInterfaceEditor->GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateSP(InPropertyInterfaceEditor.ToSharedRef(), &FPropertyInterfaceEditor::FillToolbar));
	InPropertyInterfaceEditor->AddToolbarExtender(Extender);
}

void FPropertyInterfaceEditorApplicationMode::PreDeactivateMode()
{
	FBlueprintEditorApplicationMode::PreDeactivateMode();
	OnPreDeactivateMode.Broadcast(*this);
}

void FPropertyInterfaceEditorApplicationMode::PostActivateMode()
{
	OnPostActivateMode.Broadcast(*this);
	FBlueprintEditorApplicationMode::PostActivateMode();
}

UPropertyInterfaceBlueprint* FPropertyInterfaceEditorApplicationMode::GetBlueprint() const
{
	if (FPropertyInterfaceEditor* Editor = MyPropertyInterfaceEditor.Pin().Get() )
	{
		return Editor->GetPropertyInterfaceBlueprintObj();
	}
	else
	{
		return NULL;
	}
}

TSharedPtr<FPropertyInterfaceEditor> FPropertyInterfaceEditorApplicationMode::GetBlueprintEditor() const
{
	return MyPropertyInterfaceEditor.Pin();
}

void FPropertyInterfaceEditorApplicationMode::RegisterTabFactories(TSharedPtr<FTabManager> InTabManager)
{
	TSharedPtr<FPropertyInterfaceEditor> BP = GetBlueprintEditor();

	BP->RegisterToolbarTab(InTabManager.ToSharedRef());
	BP->PushTabFactories(TabFactories);
}

#undef LOCTEXT_NAMESPACE
