// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/RigVMEditorGraphExplorerTabSummoner.h"
#include "Widgets/SRigVMEditorGraphExplorer.h"
#include "Editor/RigVMEditor.h"

#define LOCTEXT_NAMESPACE "RigVMEditorGraphExplorerTabSummoner"

FRigVMEditorGraphExplorerTabSummoner::FRigVMEditorGraphExplorerTabSummoner(const TSharedRef<FRigVMEditor>& InRigVMEditor)
	: FWorkflowTabFactory(TabID, InRigVMEditor)
	, RigVMEditor(InRigVMEditor)
{
	TabLabel = LOCTEXT("RigVMEditorGraphExplorerTabLabel", "Graph Explorer");
	TabIcon = FSlateIcon(TEXT("RigVMEditorStyle"), "EditorGraphExplorer.TabIcon");

	bIsSingleton = true;

	ViewMenuDescription = LOCTEXT("RigVMEditorGraphExplorer_ViewMenu_Desc", "Graph Explorer");
	ViewMenuTooltip = LOCTEXT("RigVMEditorGraphExplorer_ViewMenu_ToolTip", "Show the RigVM Editor Graph Explorer tab");
}

TSharedRef<SWidget> FRigVMEditorGraphExplorerTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	return SNew(SRigVMEditorGraphExplorer, RigVMEditor.Pin().ToSharedRef());
}

#undef LOCTEXT_NAMESPACE 
