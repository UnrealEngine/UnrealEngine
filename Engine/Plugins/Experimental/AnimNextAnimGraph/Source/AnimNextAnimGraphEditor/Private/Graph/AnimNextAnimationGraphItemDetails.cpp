// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextAnimationGraphItemDetails.h"

#include "AnimNextAnimGraphWorkspaceAssetUserData.h"
#include "ClassIconFinder.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "Entries/AnimNextAnimationGraphEntry.h"
#include "InstancedStruct.h"
#include "WorkspaceItemMenuContext.h"
#include "IWorkspaceEditor.h"
#include "ScopedTransaction.h"
#include "RigVMModel/RigVMClient.h"
#include "ToolMenus.h"
#include "Entries/AnimNextDataInterfaceEntry.h"
#include "Graph/AnimNextAnimationGraph_EditorData.h"

#define LOCTEXT_NAMESPACE "FAnimNextAnimationGraphItemDetails"

namespace UE::AnimNext::Editor
{

void FAnimNextAnimationGraphItemDetails::RegisterToolMenuExtensions()
{
	FToolMenuOwnerScoped OwnerScoped(TEXT("FAnimNextAnimationGraphItemDetails"));
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("WorkspaceOutliner.ItemContextMenu");
	if (Menu == nullptr)
	{
		return;
	}

	Menu->AddDynamicSection(TEXT("AnimNextAssetItem"), FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
	{
		UWorkspaceItemMenuContext* WorkspaceItemContext = InMenu->FindContext<UWorkspaceItemMenuContext>();
		const UAssetEditorToolkitMenuContext* AssetEditorContext = InMenu->FindContext<UAssetEditorToolkitMenuContext>();
		if (WorkspaceItemContext == nullptr || AssetEditorContext == nullptr)
		{
			return;
		}

		const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorContext->Toolkit.Pin());
		if(!WorkspaceEditor.IsValid())
		{
			return;
		}

		if (WorkspaceItemContext->SelectedExports.Num() != 1)
		{
			return;
		}

		TInstancedStruct<FWorkspaceOutlinerItemData>& Data = WorkspaceItemContext->SelectedExports[0].GetData();
		if (!Data.IsValid() || !Data.GetScriptStruct()->IsChildOf(FAnimNextAnimationGraphOutlinerData::StaticStruct()))
		{
			return;
		}

		const FAnimNextAnimationGraphOutlinerData& OutlinerData = Data.Get<FAnimNextAnimationGraphOutlinerData>();
		UAnimNextAnimationGraph* Asset = OutlinerData.GetAnimationGraph();
		if(Asset == nullptr)
		{
			return;
		}

		UAnimNextAnimationGraph_EditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextAnimationGraph_EditorData>(Asset);
		if(EditorData == nullptr)
		{
			return;
		}

		FToolMenuSection& AssetSection = InMenu->AddSection("AnimNextAsset", LOCTEXT("AnimNextAssetSectionLabel", "AnimNext Asset"));
		const UClass* SubEntryClass = UAnimNextAnimationGraphEntry::StaticClass();

		static FTextFormat AddEntryLabelFormat(LOCTEXT("AddEntryLabelFormat", "Add {0}"));
		static FTextFormat AddEntryTooltipFormat(LOCTEXT("AddEntryTooltipFormat", "Adds a new {0} to this asset"));

		AssetSection.AddMenuEntry(
			SubEntryClass->GetFName(),
			FText::Format(AddEntryLabelFormat, SubEntryClass->GetDisplayNameText()),
			FText::Format(AddEntryTooltipFormat, SubEntryClass->GetDisplayNameText()),
			FSlateIconFinder::FindIconForClass(SubEntryClass, "ClassIcon.Object"),
			FUIAction(
				FExecuteAction::CreateWeakLambda(WorkspaceItemContext, [&OutlinerData, EditorData]()
				{
					FScopedTransaction Transaction(LOCTEXT("AddAnimationGraph", "Add Animation Graph"));
					EditorData->AddAnimationGraph(TEXT("Root"));
				})
			));
	}));
}

void FAnimNextAnimationGraphItemDetails::UnregisterToolMenuExtensions()
{
	if(UToolMenus* ToolMenus = UToolMenus::Get())
	{
		ToolMenus->UnregisterOwnerByName("FAnimNextAnimationGraphItemDetails");
	}
}

}

#undef LOCTEXT_NAMESPACE // "FAnimNextGraphItemDetails"