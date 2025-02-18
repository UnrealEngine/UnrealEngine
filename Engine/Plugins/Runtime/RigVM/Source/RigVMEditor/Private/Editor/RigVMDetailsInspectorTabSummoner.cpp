// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/RigVMDetailsInspectorTabSummoner.h"
#include "Editor/SRigVMDetailsInspector.h"
#include "Editor/RigVMNewEditor.h"

#define LOCTEXT_NAMESPACE "RigVMDetailsInspectorTabSummoner"

FRigVMDetailsInspectorTabSummoner::FRigVMDetailsInspectorTabSummoner(const TSharedRef<FRigVMNewEditor>& InRigVMEditor)
	: FWorkflowTabFactory(TabID(), InRigVMEditor.Get().GetHostingApp())
	, RigVMEditor(InRigVMEditor)
{
	TabLabel = LOCTEXT("RigVMDetailsInspectorTabLabel", "Details");
	TabIcon = FSlateIcon(TEXT("RigVMEditorStyle"), "DetailsInspector.TabIcon");

	bIsSingleton = true;

	ViewMenuDescription = LOCTEXT("RigVMDetailsInspector_ViewMenu_Desc", "Details");
	ViewMenuTooltip = LOCTEXT("RigVMDetailsInspector_ViewMenu_ToolTip", "Show the RigVM Details tab");
}

TSharedRef<SWidget> FRigVMDetailsInspectorTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	TSharedRef<SRigVMDetailsInspector> Inspector = SNew(SRigVMDetailsInspector)
	.Editor(RigVMEditor);
	
	RigVMEditor.Pin()->SetInspector(Inspector);
	return Inspector;
}

#undef LOCTEXT_NAMESPACE 
