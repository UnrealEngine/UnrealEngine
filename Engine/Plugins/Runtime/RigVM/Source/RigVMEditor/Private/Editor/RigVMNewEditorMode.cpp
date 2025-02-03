// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/RigVMNewEditorMode.h" 
#include "BlueprintEditorTabs.h"
#include "SBlueprintEditorToolbar.h"
#include "Editor/RigVMExecutionStackTabSummoner.h"
#include "Editor/RigVMEditorGraphExplorerTabSummoner.h"
#include "ToolMenus.h"
#include "Editor/RigVMNewEditor.h"
#include "RigVMBlueprint.h"

const FName FRigVMNewEditorApplicationModes::StandardRigVMEditorMode() { static FName Mode = TEXT("GraphName"); return Mode; };
const FName FRigVMNewEditorApplicationModes::RigVMDefaultsMode() { static FName Mode = TEXT("DefaultsName"); return Mode; };

FRigVMNewEditorMode::FRigVMNewEditorMode(const TSharedRef<FRigVMNewEditor>& InRigVMEditor)
	: FApplicationMode(FRigVMEditorModes::RigVMEditorMode, FRigVMEditorModes::GetLocalizedMode)
{
	Editor = InRigVMEditor;
	RigVMBlueprintPtr = InRigVMEditor->GetRigVMBlueprint();

	TabFactories.RegisterFactory(MakeShared<FRigVMExecutionStackTabSummoner>(InRigVMEditor));
	TabFactories.RegisterFactory(MakeShared<FRigVMEditorGraphExplorerTabSummoner>(InRigVMEditor));

	TabLayout = FTabManager::NewLayout("Standalone_RigVMEditMode_Layout_v1.5")
		->AddArea
		(
			// Main application area
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					//	Left bottom - rig/hierarchy
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(FRigVMExecutionStackTabSummoner::TabID, ETabState::OpenedTab)
					->AddTab(FRigVMEditorGraphExplorerTabSummoner::TabID, ETabState::OpenedTab)
				)
				->Split
				(
					// Middle 
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.6f)
					->Split
					(
						// Middle top - document edit area
						FTabManager::NewStack()
						->SetSizeCoefficient(0.8f)
						->AddTab("Document", ETabState::ClosedTab)
					)
				)
			)
		);
}

void FRigVMNewEditorMode::RegisterTabFactories(TSharedPtr<FTabManager> InTabManager)
{
	TSharedPtr<FRigVMNewEditor> BP = Editor.Pin();

	// Mode-specific setup
	BP->PushTabFactories(TabFactories);
}

void FRigVMNewEditorMode::PostActivateMode()
{
	// Reopen any documents that were open when the blueprint was last saved
	TSharedPtr<FRigVMNewEditor> BP = Editor.Pin();
	BP->RestoreEditedObjectState();
	BP->SetupViewForBlueprintEditingMode();

	FApplicationMode::PostActivateMode();
}
