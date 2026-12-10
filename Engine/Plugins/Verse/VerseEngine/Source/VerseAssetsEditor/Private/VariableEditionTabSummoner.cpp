// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VariableEditionTabSummoner.h"

#include "PropertyInterfaceEditor.h"
#include "SPropertyInterfaceView.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceEditor"

const FName FVariableEditionTabSummoner::TabID(TEXT("VariableEdition"));

FVariableEditionTabSummoner::FVariableEditionTabSummoner(TSharedPtr<class FPropertyInterfaceEditor> InBlueprintEditor)
	: FWorkflowTabFactory(TabID, InBlueprintEditor)
	, BlueprintEditor(InBlueprintEditor)
{
	TabLabel = LOCTEXT("VariableEditionTabLabel", "Property Interface Editor");
//TODOYO: plug icon when received.	TabIcon = FSlateIcon(FUMGStyle::GetStyleSetName(), "Designer.TabIcon");

	bIsSingleton = true;

	ViewMenuDescription = LOCTEXT("PropertyInterfaceEditor_ViewMenu_Desc", "Property Interface Editor");
	ViewMenuTooltip = LOCTEXT("PropertyInterfaceEditor_ViewMenu_ToolTip", "Show the Property Interface Editor");
}

TSharedRef<SWidget> FVariableEditionTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	TSharedPtr<FPropertyInterfaceEditor> BlueprintEditorPtr = StaticCastSharedPtr<FPropertyInterfaceEditor>(BlueprintEditor.Pin());

	return SNew(SPropertyInterfaceView, BlueprintEditorPtr)
		.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("PropertyInterfaceEditor")));
}

#undef LOCTEXT_NAMESPACE 
