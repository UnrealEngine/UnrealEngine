// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/WorldBookmarkModule.h"
#include "WorldBookmark/WorldBookmark.h"
#include "WorldBookmark/WorldBookmarkCommands.h"
#include "WorldBookmark/WorldBookmarkDetailsCustomization.h"
#include "WorldBookmark/WorldBookmarkEditorSettings.h"
#include "WorldBookmark/WorldBookmarkStyle.h"
#include "WorldBookmark/Browser/SWorldBookmarkBrowser.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "EditorState/EditorStateSubsystem.h"
#include "EditorState/WorldEditorState.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/WorldSettings.h"
#include "LevelEditor.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PropertyEditorModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

IMPLEMENT_MODULE(FWorldBookmarkModule, WorldBookmark);

#define LOCTEXT_NAMESPACE "WorldBookmark"

const FName WorldBookmarkBrowserTabId("WorldBookmarkBrowser");

void FWorldBookmarkModule::StartupModule()
{
	if (GIsEditor && !IsRunningCommandlet())
	{
		FWorldBookmarkCommands::Register();

		FLevelEditorModule& LevelEditorModule = FModuleManager::Get().LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		LevelEditorModule.OnRegisterTabs().AddRaw(this, &FWorldBookmarkModule::RegisterWorldBookmarkBrowserTab);

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		ClassesToUnregisterOnShutdown.Add(UWorldBookmark::StaticClass()->GetFName());
		PropertyModule.RegisterCustomClassLayout(UWorldBookmark::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FWorldBookmarkDetailsCustomization::MakeInstance));

		StructsToUnregisterOnShutdown.Add(FWorldBookmarkCategory::StaticStruct()->GetFName());
		PropertyModule.RegisterCustomPropertyTypeLayout(FWorldBookmarkCategory::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FWorldBookmarkCategoryCustomization::MakeInstance));

		// When deleting a world, also delete associated bookmarks
		OnAddExtraObjectsToDeleteDelegateHandle = FEditorDelegates::OnAddExtraObjectsToDelete.AddRaw(this, &FWorldBookmarkModule::OnAddExtraObjectsToDelete);

		// Override the loading of the default startup map if the user specified a Home Bookmark
		OnEditorLoadDefaultStartupMapHandle = FEditorDelegates::OnEditorLoadDefaultStartupMap.AddRaw(this, &FWorldBookmarkModule::OnEditorLoadDefaultStartupMap);

		// Listen for map change events
		OnMapChangedHandle = LevelEditorModule.OnMapChanged().AddRaw(this, &FWorldBookmarkModule::OnMapChanged);

		// Validate level default bookmark changes
		OnDefaultBookmarkChangedHandle = AWorldSettings::OnDefaultBookmarkChanged.AddRaw(this, &FWorldBookmarkModule::OnDefaultBookmarkChanged);
	}
}

void FWorldBookmarkModule::ShutdownModule()
{
	if (GIsEditor && !IsRunningCommandlet())
	{
		if (FLevelEditorModule* LevelEditorModule = FModuleManager::Get().GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			LevelEditorModule->OnRegisterTabs().RemoveAll(this);

			if (TSharedPtr<FTabManager> TabManager = LevelEditorModule->GetLevelEditorTabManager())
			{
				TabManager->UnregisterTabSpawner(WorldBookmarkBrowserTabId);
			}

			LevelEditorModule->OnMapChanged().Remove(OnMapChangedHandle);
		}		

		if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			for (const FName& ClassName : ClassesToUnregisterOnShutdown)
			{
				PropertyModule->UnregisterCustomClassLayout(ClassName);
			}

			for (const FName& StructName : StructsToUnregisterOnShutdown)
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(StructName);
			}
		}

		AWorldSettings::OnDefaultBookmarkChanged.Remove(OnDefaultBookmarkChangedHandle);

		ClassesToUnregisterOnShutdown.Empty();
		StructsToUnregisterOnShutdown.Empty();

		FEditorDelegates::OnAddExtraObjectsToDelete.Remove(OnAddExtraObjectsToDeleteDelegateHandle);
		FEditorDelegates::OnEditorLoadDefaultStartupMap.Remove(OnEditorLoadDefaultStartupMapHandle);
	}
}

void FWorldBookmarkModule::RegisterWorldBookmarkBrowserTab(TSharedPtr<FTabManager> InTabManager)
{
	const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();

	const FSlateIcon WorldPartitionIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), "WorldBookmark.TabIcon");

	InTabManager->RegisterTabSpawner(WorldBookmarkBrowserTabId,
		FOnSpawnTab::CreateRaw(this, &FWorldBookmarkModule::SpawnWorldBookmarkBrowserTab))
		.SetDisplayName(LOCTEXT("WorldBookmarks", "World Bookmarks"))
		.SetTooltipText(LOCTEXT("WorldBookmarksTooltipText", "Open the World Bookmarks browser."))
		.SetGroup(MenuStructure.GetLevelEditorWorldPartitionCategory())
		.SetIcon(WorldPartitionIcon);
}

TSharedRef<SDockTab> FWorldBookmarkModule::SpawnWorldBookmarkBrowserTab(const FSpawnTabArgs& Args)
{
	TSharedRef<SDockTab> NewTab =
		SNew(SDockTab)
		.Label(LOCTEXT("WorldBookmarkBrowserTab", "World Bookmarks"))
		[
			CreateWorldBookmarkBrowser()
		];

	return NewTab;
}

TSharedRef<SWidget> FWorldBookmarkModule::CreateWorldBookmarkBrowser()
{
	return SNew(UE::WorldBookmark::Browser::SWorldBookmarkBrowser);
}

void FWorldBookmarkModule::OnAddExtraObjectsToDelete(const TArray<UObject*>& InObjectsToDelete, TSet<UObject*>& OutSecondaryObjects)
{
	// Gather a list of worlds
	TArray<const UWorld*> WorldsPendingDelete;
	for (const UObject* Object : InObjectsToDelete)
	{
		if (const UWorld* World = Cast<UWorld>(Object))
		{
			WorldsPendingDelete.Add(World);
		}
	}

	// If we are deleting worlds
	if (!WorldsPendingDelete.IsEmpty())
	{
		// Scan the asset registry and look for bookmarks for these worlds
		FARFilter ArFilter;
		ArFilter.ClassPaths.Add(UWorldBookmark::StaticClass()->GetClassPathName());
		ArFilter.bRecursiveClasses = true;
		for (const UWorld* WorldPendingDelete : WorldsPendingDelete)
		{
			ArFilter.TagsAndValues.Emplace(UWorldBookmark::GetWorldNameAssetTag(), WorldPendingDelete->GetPathName());
		}
		TArray<FAssetData> AssetsData;
		IAssetRegistry::GetChecked().GetAssets(ArFilter, AssetsData);

		// We've found some bookmarks related to these worlds, ask the user if they want to delete them
		if (!AssetsData.IsEmpty())
		{
			FTextBuilder TextBuilder;
			
			int32 NbLines = 0;
			const int32 MaxNbLines = 5;
			for (const FAssetData& AssetData : AssetsData)
			{
				if (++NbLines > MaxNbLines)
				{
					TextBuilder.AppendLineFormat(LOCTEXT("DeleteMatchingBookmarks_OverflowList", "    ({0} more assets...)"), FText::AsNumber(AssetsData.Num() - MaxNbLines));
					break;
				}

				TextBuilder.AppendLineFormat(LOCTEXT("DeleteMatchingBookmarks_AssetList", "    {0}"), FText::FromString(AssetData.PackageName.ToString()));
			}

			const FText AllAssetsText = TextBuilder.ToText();
			const FText MessageBoxTitle = LOCTEXT("DeleteMatchingBookmarks_Title", "Delete World Bookmark(s)?");
			const FText MessageBoxTextSingleAsset = FText::Format(LOCTEXT("DeleteMatchingBookmark_Text", "This world is referenced by a World Bookmark. Do you wish to delete this asset too?\n{0}"), AllAssetsText);
			const FText MessageBoxTextMultipleAssets = FText::Format(LOCTEXT("DeleteMatchingBookmarks_Text", "This world is referenced by {0} World Bookmarks. Do you wish to delete those assets too?\n{1}"), FText::AsNumber(AssetsData.Num()), AllAssetsText);

			const EAppReturnType::Type Response = FMessageDialog::Open(EAppMsgCategory::Info, EAppMsgType::YesNo, AssetsData.Num() > 1 ? MessageBoxTextMultipleAssets : MessageBoxTextSingleAsset, MessageBoxTitle);
			if (Response == EAppReturnType::Yes)
			{
				for (const FAssetData& AssetData : AssetsData)
				{
					if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(AssetData.GetAsset()))
					{
						OutSecondaryObjects.Add(WorldBookmark);
					}
				}
			}
		}
	}
}

void FWorldBookmarkModule::OnMapChanged(UWorld* InWorld, EMapChangeType InMapChangeType)
{
	if (InMapChangeType != EMapChangeType::LoadMap)
	{
		return;
	}

	// Load the default bookmark if the user has that option enabled
	const UWorldBookmarkEditorPerProjectUserSettings* Settings = GetDefault<UWorldBookmarkEditorPerProjectUserSettings>();
	if (Settings->bEnableDefaultBookmarks)
	{
		// Skip loading the default bookmark if the map change was actually caused by loading a bookmark
		if (!UEditorStateSubsystem::Get()->IsRestoringEditorState())
		{
			if (IsDefaultBookmarkValid(InWorld->GetWorldSettings()))
			{
				// At this point, make sure we are really dealing with a World Bookmark. Otherwise, do nothing.
				if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(InWorld->GetWorldSettings()->GetDefaultBookmark()))
				{
					UE_LOG(LogWorldBookmark, Display, TEXT("Loading default bookmark %s"), *WorldBookmark->GetPathName());
					WorldBookmark->Load();
				}
			}
			else
			{					
				ShowInvalidDefaultBookmarkNotification(LOCTEXT("DefaultBookmarkIncorrectWorld_OnMapChanged", "Default bookmark not applied"));
			}
		}
	}
}

void FWorldBookmarkModule::OnDefaultBookmarkChanged(AWorldSettings* InWorldSettings)
{
	if (!IsDefaultBookmarkValid(InWorldSettings))
	{
		ShowInvalidDefaultBookmarkNotification(LOCTEXT("DefaultBookmarkIncorrectWorld_OnDefaultBookmarkChanged", "Invalid default bookmark"));
		InWorldSettings->SetDefaultBookmark(nullptr);
	}
}

bool FWorldBookmarkModule::IsDefaultBookmarkValid(const AWorldSettings* InWorldSettings) const
{
	UWorldBookmark* WorldBookmark = InWorldSettings ? Cast<UWorldBookmark>(InWorldSettings->GetDefaultBookmark()) : nullptr;
	if (!WorldBookmark)
	{
		return true; // Not specifying any bookmark (or, possibly, another type of bookmark) is valid
	}

	// Validate that the world bookmark's world is our actual world
	TSoftObjectPtr<UWorld> BookmarkWorld = WorldBookmark->GetEditorState<UWorldEditorState>()->GetStateWorld();
	return BookmarkWorld == InWorldSettings->GetWorld();
}

void FWorldBookmarkModule::ShowInvalidDefaultBookmarkNotification(const FText& InNotificationTitle) const
{
	// Show toast.
	FNotificationInfo Info(InNotificationTitle);
	Info.SubText = LOCTEXT("DefaultBookmarkIncorrectWorld_NotificationSubText", "The default bookmark is referencing another world");
	Info.ExpireDuration = 5.0f;
	Info.bFireAndForget = true;
	Info.Image = FCoreStyle::Get().GetBrush(TEXT("MessageLog.Warning"));
	Info.HyperlinkText = LOCTEXT("DefaultBookmarkIncorrectWorld_ShowWorldSettings", "Show World Settings");
	Info.Hyperlink = FSimpleDelegate::CreateLambda([=]()
	{
		// Open the World Settings tab
		FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		LevelEditorModule.GetLevelEditorTabManager()->TryInvokeTab(FName("WorldSettingsTab"));
	});

	FSlateNotificationManager::Get().AddNotification(Info);
}

void FWorldBookmarkModule::OnEditorLoadDefaultStartupMap(FCanLoadMap& InOutCanLoadDefaultStartupMap)
{
	const UWorldBookmarkEditorPerProjectUserSettings* Settings = GetDefault<UWorldBookmarkEditorPerProjectUserSettings>();
	if (Settings->bEnableHomeBookmark)
	{
		if (UWorldBookmark* HomeBookmark = Settings->HomeBookmark.LoadSynchronous())
		{
			UE_LOG(LogWorldBookmark, Display, TEXT("Loading home bookmark %s"), *Settings->HomeBookmark.ToString());
			HomeBookmark->Load();

			// If the bookmark world was loaded successfully, prevent the loading of the default startup map.
			// Verify that the current map now matches the one from the bookmark
			TSoftObjectPtr<UWorld> BookmarkWorld = HomeBookmark->GetEditorState<UWorldEditorState>()->GetStateWorld();
			if (GEditor->GetEditorWorldContext().World() == BookmarkWorld)
			{
				InOutCanLoadDefaultStartupMap.SetFalse();
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
