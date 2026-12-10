// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DefaultValuesTabSummoner.h"
#include "PropertyInterfaceDefaultValueView.h"
#include "PropertyInterfaceEditor.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceEditor"

const FName FDefaultValuesTabSummoner::TabID(TEXT("DefaultValues"));

FDefaultValuesTabSummoner::FDefaultValuesTabSummoner(TSharedPtr<class FPropertyInterfaceEditor> InBlueprintEditor)
	: FWorkflowTabFactory(TabID, InBlueprintEditor)
	, BlueprintEditor(InBlueprintEditor)
{
	TabLabel = LOCTEXT("DefaultValuesTabLabel", "Default Values");
//TODOZN: plug icon when received.	TabIcon = FSlateIcon(FUMGStyle::GetStyleSetName(), "Designer.TabIcon");

	bIsSingleton = true;

	ViewMenuDescription = LOCTEXT("DefaultPropertyInterfaceEditor_ViewMenu_Desc", "Default Values");
	ViewMenuTooltip = LOCTEXT("DefaultPropertyInterfaceEditor_ViewMenu_ToolTip", "Show the default values of variables");
}

TSharedRef<SWidget> FDefaultValuesTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	TSharedPtr<FPropertyInterfaceEditor> BlueprintEditorPtr = StaticCastSharedPtr<FPropertyInterfaceEditor>(BlueprintEditor.Pin());

	TSharedPtr<FPropertyInterfaceDefaultValueView> DefaultValueView = MakeShareable(new FPropertyInterfaceDefaultValueView(BlueprintEditorPtr->GetPropertyInterfaceBlueprintObj()));
	DefaultValueView->Initialize();

	return DefaultValueView->GetWidget().ToSharedRef();
}

#undef LOCTEXT_NAMESPACE 
