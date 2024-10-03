// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/AssetDefinition_WorldBookmark.h"
#include "WorldBookmark/WorldBookmark.h"
#include "ContentBrowserMenuContexts.h"
#include "Toolkits/SimpleAssetEditor.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "AssetTypeActions"

EAssetCommandResult UAssetDefinition_WorldBookmark::ActivateAssets(const FAssetActivateArgs& ActivateArgs) const
{
	bOpenFromContentBrowser = true;
	return Super::ActivateAssets(ActivateArgs);
}

EAssetCommandResult UAssetDefinition_WorldBookmark::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	const TArray<UWorldBookmark*> WorldBookmarks = OpenArgs.LoadObjects<UWorldBookmark>();
	check(WorldBookmarks.Num() > 0);

	bool bEditAsset = bOpenFromContentBrowser;
	bOpenFromContentBrowser = false;

	if (bEditAsset)
	{
		for (UWorldBookmark* WorldBookmark : WorldBookmarks)
		{
			FSimpleAssetEditor::CreateEditor(EToolkitMode::Standalone, OpenArgs.ToolkitHost, WorldBookmark);
		}
	}
	else
	{
		UWorldBookmark* WorldBookmark = WorldBookmarks[0];
		check(WorldBookmark != nullptr);
		WorldBookmark->Load();
	}

	return EAssetCommandResult::Handled;
}


//--------------------------------------------------------------------
// Menu Extensions
//--------------------------------------------------------------------
namespace MenuExtension_Bookmark
{	
	bool CanExecuteBookmarkAction(const FToolMenuContext& InContext)
	{
		if (UContentBrowserAssetContextMenuContext::GetNumAssetsSelected(InContext) != 1)
		{
			return false;
		}

		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		const TArray<UWorldBookmark*> WorldBookmarks = Context->LoadSelectedObjects<UWorldBookmark>();
		return WorldBookmarks.Num() == 1 && WorldBookmarks[0] != nullptr;
	}

	void ExecuteGoToWorldBookmark(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		const TArray<UWorldBookmark*> WorldBookmarks = Context->LoadSelectedObjects<UWorldBookmark>();
		
		if (ensure(WorldBookmarks.Num() == 1 && WorldBookmarks[0] != nullptr))
		{
			WorldBookmarks[0]->Load();
		}
	}

	void ExecuteUpdateWorldBookmark(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		const TArray<UWorldBookmark*> WorldBookmarks = Context->LoadSelectedObjects<UWorldBookmark>();

		if (ensure(WorldBookmarks.Num() == 1 && WorldBookmarks[0] != nullptr))
		{			
			WorldBookmarks[0]->Update();
		}
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, []
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UWorldBookmark::StaticClass());

			FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
			Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
			{
				const TAttribute<FText> Label = LOCTEXT("WorldBookmark_GoTo", "Go To");
				const TAttribute<FText> ToolTip = LOCTEXT("WorldBookmark_GoToTooltip", "Will open the world and apply the editor state saved with this bookmark.");
				const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "WorldPartition.WorldBookmark.GoTo");

				FToolUIAction UIAction;
				UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteGoToWorldBookmark);
				UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteBookmarkAction);

				InSection.AddMenuEntry("Bookmark_Edit", Label, ToolTip, Icon, UIAction);
			}));

			Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
			{
				const TAttribute<FText> Label = LOCTEXT("WorldBookmark_Update", "Update");
				const TAttribute<FText> ToolTip = LOCTEXT("WorldBookmark_UpdateTooltip", "Update the bookmark with the current loaded state of the current loaded world.");
				const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "WorldPartition.WorldBookmark.Update");
					
				FToolUIAction UIAction;
				UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteUpdateWorldBookmark);
				UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteBookmarkAction);

				InSection.AddMenuEntry("WorldBookmark_Update", Label, ToolTip, Icon, UIAction);
			}));
		}));
	});
}

#undef LOCTEXT_NAMESPACE
