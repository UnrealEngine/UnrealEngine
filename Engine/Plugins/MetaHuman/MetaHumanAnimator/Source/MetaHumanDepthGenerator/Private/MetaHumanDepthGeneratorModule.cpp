// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDepthGeneratorModule.h"
#include "CaptureData.h"
#include "MetaHumanDepthGeneration.h"
#include "ContentBrowserMenuContexts.h"
#include "ToolMenu.h"
#include "ToolMenuDelegates.h"

#define LOCTEXT_NAMESPACE "MetaHumanDepthGeneratorModule"

void FMetaHumanDepthGeneratorModule::StartupModule()
{
	UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UFootageCaptureData::StaticClass());
	FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
	Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
	{
		if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InSection))
		{
			const TAttribute<FText> Label = LOCTEXT("GenerateDepth", "Generate Depth");
			const TAttribute<FText> ToolTip = LOCTEXT("GenerateDepth_Tooltip", "Generate depth images using the current stereo views and camera calibration");
			const FSlateIcon Icon = FSlateIcon(TEXT("MetaHumanIdentityStyle"), TEXT("ClassIcon.FootageCaptureData"), TEXT("ClassIcon.FootageCaptureData"));
				
			FToolUIAction UIAction;
			UIAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext& InContext)
			{
				const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);

				for (UObject* SelectedObject : Context->LoadSelectedObjectsIfNeeded())
				{
					if (UFootageCaptureData* FootageCaptureData = Cast<UFootageCaptureData>(SelectedObject))
					{
						FMetaHumanDepthGeneration::GenerateFootageCaptureDataDepth(FootageCaptureData);
					}
				}
			});
			InSection.AddMenuEntry("GenerateFootageCaptureDataDepth", Label, ToolTip, Icon, UIAction);
		}
	}));
}

void FMetaHumanDepthGeneratorModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FMetaHumanDepthGeneratorModule, MetaHumanDepthGenerator)

#undef LOCTEXT_NAMESPACE