// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Filters.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserLog.h"
#include "FrontendFilterBase.h"
#include "IContentBrowserDataModule.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "PluginDescriptor.h"
#include "UObject/ObjectSaveContext.h"

#define LOCTEXT_NAMESPACE "ContentBrowser"

/** 
 * FFilter_ShowRedirectors 
 */

FFilter_ShowRedirectors::FFilter_ShowRedirectors(TSharedPtr<FFrontendFilterCategory> InCategory)
	: FFrontendFilter(InCategory)
{
}

/** Returns the human readable name for this filter */
FText FFilter_ShowRedirectors::GetDisplayName() const
{
	return LOCTEXT("FrontendFilter_ShowRedirectors", "Show Redirectors");
}

/** Returns the tooltip for this filter, shown in the filters menu */
FText FFilter_ShowRedirectors::GetToolTipText() const
{
	return LOCTEXT("FrontendFilter_ShowRedirectorsToolTip", "Allow display of Redirectors.");
}

/** Returns the name of the icon to use in menu entries */
FName FFilter_ShowRedirectors::GetIconName() const
{
	return NAME_None;
}

/** Notification that the filter became active or inactive */
void FFilter_ShowRedirectors::ActiveStateChanged(bool bActive)
{
	// Do nothing, filter state is queried externally e.g. by SContentBrowser
}

/** Can be overriden for custom FilterBar subclasses to save settings, currently not implemented in any gneeric Filter Bar */
void FFilter_ShowRedirectors::SaveSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) const 
{

}

/** Can be overriden for custom FilterBar subclasses to load settings, currently not implemented in any gneeric Filter Bar */
void FFilter_ShowRedirectors::LoadSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) 
{

}

/** 
 * FFilter_OtherDevelopers 
 */

FFilter_HideOtherDevelopers::FFilter_HideOtherDevelopers(TSharedPtr<FFrontendFilterCategory> InCategory, FName InFilterBarIdentifier)
	: FFrontendFilter(InCategory)
	, FilterBarIdentifier(InFilterBarIdentifier)
	, PathPermissionList(MakeShared<FPathPermissionList>())
{
	UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
	ItemDataUpdatedHandle = ContentBrowserData->OnItemDataUpdated().AddRaw(this, &FFilter_HideOtherDevelopers::HandleItemDataUpdated);
	ItemDataRefreshedHandle = ContentBrowserData->OnItemDataRefreshed().AddRaw(this, &FFilter_HideOtherDevelopers::HandleItemDataRefreshed);

	BuildFilter();
}

FFilter_HideOtherDevelopers::~FFilter_HideOtherDevelopers()
{
	if (IContentBrowserDataModule* ContentBrowserModule = IContentBrowserDataModule::GetPtr())
	{
		if (UContentBrowserDataSubsystem* ContentBrowserData = ContentBrowserModule->GetSubsystem())
		{
			ContentBrowserData->OnItemDataUpdated().Remove(ItemDataUpdatedHandle);
			ContentBrowserData->OnItemDataRefreshed().Remove(ItemDataRefreshedHandle);
		}
	}
}

TSharedRef<const FPathPermissionList> FFilter_HideOtherDevelopers::GetPathPermissionList() 
{
	return PathPermissionList;
}

void FFilter_HideOtherDevelopers::BuildFilter()
{
	static const FName NAME_OtherDevelopers{"OtherDevelopers"};
	// Update list of other developer folders and put into permission list 
	FName BaseDevelopersPath{TEXTVIEW("/Game/Developers")};
	FName UserDeveloperFolder(TStringBuilder<256>{ InPlace, BaseDevelopersPath, TEXTVIEW("/"), FPaths::GameUserDeveloperFolderName() });

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	TArray<FName> ChildPaths;
	AssetRegistry.GetSubPaths(BaseDevelopersPath, ChildPaths, false);
	TSet<FName> PreviousPaths = MoveTemp(OtherDeveloperFolders);
	OtherDeveloperFolders.Reset();
	OtherDeveloperFolders.Append(TSet<FName>(ChildPaths));
	OtherDeveloperFolders.Remove(UserDeveloperFolder);
	if (OtherDeveloperFolders.Num() != PreviousPaths.Num() || OtherDeveloperFolders.Difference(PreviousPaths).Num() != 0
		|| PreviousPaths.Difference(OtherDeveloperFolders).Num() != 0)
	{
		UE_LOGF(LogContentBrowser, Verbose, "[%ls] FFilterHideOtherDevelopers rebuilt exclusion list: %ls", *FilterBarIdentifier.ToString(), 
			*FString::JoinBy(OtherDeveloperFolders, TEXT(","), UE_PROJECTION_MEMBER(FName, ToString)));
		
		// Recreate the permission list so that the content browser can do pointer comparison to tell that the list has changed rather than tbinding the delegate
		PathPermissionList = MakeShared<FPathPermissionList>();
		for (FName OtherPath : OtherDeveloperFolders)
		{
			PathPermissionList->AddDenyListItem(NAME_OtherDevelopers, WriteToString<256>(OtherPath).ToView());
		}
		BroadcastChangedEvent();
	}
	else
	{
		UE_LOGF(LogContentBrowser, Verbose, "[%ls] FFilterHideOtherDevelopers keeping previous exclusion list", *FilterBarIdentifier.ToString());
	}
}

void FFilter_HideOtherDevelopers::HandleItemDataRefreshed()
{
	BuildFilter();
}

void FFilter_HideOtherDevelopers::HandleItemDataUpdated(TArrayView<const FContentBrowserItemDataUpdate> InUpdatedItems)
{
	const bool bNeedsRebuild = Algo::AnyOf(InUpdatedItems, [](const FContentBrowserItemDataUpdate& Update){
		FName InternalPath = Update.GetItemData().GetInternalPath();
		if (!InternalPath.IsNone() && Update.GetItemData().IsFolder() && Update.GetUpdateType() == EContentBrowserItemUpdateType::Added)
		{
			if (WriteToString<256>(InternalPath).ToView().StartsWith(TEXTVIEW("/Game/Developers"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	});	
	if (bNeedsRebuild)
	{
		BuildFilter();
	}
}

/** Returns the human readable name for this filter */
FText FFilter_HideOtherDevelopers::GetDisplayName() const
{
	return LOCTEXT("FrontendFilter_HideOtherDevelopers", "Hide Other Developers"); 
}

/** Returns the tooltip for this filter, shown in the filters menu */
FText FFilter_HideOtherDevelopers::GetToolTipText() const
{ 
	return LOCTEXT("FrontendFilter_HideOtherDevelopersTooltip", "Hide the display of assets in developer folders that aren't yours."); 
}

/** Returns the name of the icon to use in menu entries */
FName FFilter_HideOtherDevelopers::GetIconName() const
{
	return NAME_None;
}

/** Notification that the filter became active or inactive */
void FFilter_HideOtherDevelopers::ActiveStateChanged(bool bActive)
{
	if (bActive)
	{
		UE_LOGF(LogContentBrowser, Verbose, "[%ls] FFilterHideOtherDevelopers active, hiding content from other developers", *FilterBarIdentifier.ToString());
	}
	else
	{
		UE_LOGF(LogContentBrowser, Verbose, "[%ls] FFilterHideOtherDevelopers inactive, showing content from all developers", *FilterBarIdentifier.ToString());
	}
}

/** Can be overriden for custom FilterBar subclasses to save settings, currently not implemented in any gneeric Filter Bar */
void FFilter_HideOtherDevelopers::SaveSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) const
{
}

/** Can be overriden for custom FilterBar subclasses to load settings, currently not implemented in any gneeric Filter Bar */
void FFilter_HideOtherDevelopers::LoadSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString)
{
}

/**
 * FFilter_PluginDependencies
 */

FFilter_PluginDependencies::FFilter_PluginDependencies(TSharedPtr<FFrontendFilterCategory> InCategory)
	: FFrontendFilter(InCategory)
	, PathPermissionList(MakeShared<FPathPermissionList>())
{
	MapOpenedHandle = FEditorDelegates::OnMapOpened.AddRaw(this, &FFilter_PluginDependencies::HandleMapOpened);
	MapChangedHandle = FEditorDelegates::MapChange.AddRaw(this, &FFilter_PluginDependencies::HandleMapChanged);
	PostSaveWorldHandle = FEditorDelegates::PostSaveWorldWithContext.AddRaw(this, &FFilter_PluginDependencies::HandlePostSaveWorld);

	RebuildPermissionList();
}

FFilter_PluginDependencies::~FFilter_PluginDependencies()
{
	FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
	FEditorDelegates::MapChange.Remove(MapChangedHandle);
	FEditorDelegates::PostSaveWorldWithContext.Remove(PostSaveWorldHandle);
}

TSharedRef<const FPathPermissionList> FFilter_PluginDependencies::GetPathPermissionList() const
{
	return PathPermissionList;
}

bool FFilter_PluginDependencies::PassesFilter(FAssetFilterType InItem) const
{
	return !InItem.IsFile()
		|| PathPermissionList->PassesStartsWithFilter(WriteToString<256>(InItem.GetInternalPath()));
}

void FFilter_PluginDependencies::RebuildPermissionList()
{
	static const FName NAME_PluginDeps("PluginDependencyFilter");

	// Get the current editor world safely. GetEditorWorldContext() can check(false)
	// if no editor world context exists during early startup or late shutdown.
	UWorld* World = nullptr;
	if (GEditor != nullptr && GEngine != nullptr)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Editor)
			{
				World = Context.World();
				break;
			}
		}
	}

	if (World == nullptr)
	{
		CachedMountPoint = FName("__NoWorld__");
		CurrentPluginName.Empty();
		bHasValidContext = false;
		PathPermissionList = MakeShared<FPathPermissionList>();
		BroadcastChangedEvent();
		return;
	}

	const FString PackageName = World->GetOutermost()->GetName();
	const FName MountPoint = FPackageName::GetPackageMountPoint(PackageName);
	if (MountPoint == CachedMountPoint)
	{
		return;
	}

	CachedMountPoint = MountPoint;
	CurrentPluginName.Empty();
	bHasValidContext = false;
	PathPermissionList = MakeShared<FPathPermissionList>();

	PathPermissionList->AddAllowListItem(NAME_PluginDeps, TEXTVIEW("/Game/"));
	PathPermissionList->AddAllowListItem(NAME_PluginDeps, TEXTVIEW("/Engine/"));

	if (MountPoint == NAME_None || MountPoint == FName("Game"))
	{
		bHasValidContext = true;
		BroadcastChangedEvent();
		return;
	}

	const TSharedPtr<IPlugin> MapPlugin = IPluginManager::Get().FindPlugin(MountPoint.ToString());
	if (!MapPlugin.IsValid())
	{
		// Keep the /Game + /Engine allow list built above: replacing it with an empty list
		// would make the active filter fully permissive, the opposite of its contract.
		BroadcastChangedEvent();
		return;
	}

	CurrentPluginName = MapPlugin->GetName();
	bHasValidContext = true;
	PathPermissionList->AddAllowListItem(NAME_PluginDeps, MapPlugin->GetMountedAssetPath());

	for (const FPluginReferenceDescriptor& PluginRef : MapPlugin->GetDescriptor().Plugins)
	{
		if (!PluginRef.bEnabled)
		{
			continue;
		}

		const TSharedPtr<IPlugin> DepPlugin = IPluginManager::Get().FindPlugin(PluginRef.Name);
		if (DepPlugin.IsValid() && DepPlugin->IsEnabled() && DepPlugin->IsMounted() && (DepPlugin->CanContainContent() || DepPlugin->CanContainVerse()))
		{
			PathPermissionList->AddAllowListItem(NAME_PluginDeps, DepPlugin->GetMountedAssetPath());
		}
	}

	BroadcastChangedEvent();
}

void FFilter_PluginDependencies::HandleMapOpened(const FString& Filename, bool bAsTemplate)
{
	RebuildPermissionList();
}

void FFilter_PluginDependencies::HandleMapChanged(uint32 MapChangeFlags)
{
	if (MapChangeFlags & MapChangeEventFlags::NewMap)
	{
		RebuildPermissionList();
	}
}

void FFilter_PluginDependencies::HandlePostSaveWorld(UWorld* SavedWorld, FObjectPostSaveContext SaveContext)
{
	// A "Save Current Level As" into a different plugin changes the map's package (and so its
	// mount point) without firing OnMapOpened or MapChange. Rebuild so the permission list follows
	// the rename; the CachedMountPoint early-return keeps this a no-op for ordinary saves.
	RebuildPermissionList();
}

FText FFilter_PluginDependencies::GetDisplayName() const
{
	if (bHasValidContext && !CurrentPluginName.IsEmpty())
	{
		return FText::Format(LOCTEXT("FrontendFilter_PluginDependenciesWithContext", "Map Dependencies ({0})"), FText::FromString(CurrentPluginName));
	}

	return LOCTEXT("FrontendFilter_PluginDependencies", "Map Plugin Dependencies");
}

FText FFilter_PluginDependencies::GetToolTipText() const
{
	if (bHasValidContext)
	{
		return LOCTEXT("FrontendFilter_PluginDependenciesTooltip_Active", "Restricts visible content to the current map's plugin and its direct dependencies.");
	}

	return LOCTEXT("FrontendFilter_PluginDependenciesTooltip_Inactive", "When active, restricts visible content to the current map's plugin dependencies. Open a map to activate.");
}

FName FFilter_PluginDependencies::GetIconName() const
{
	return NAME_None;
}

void FFilter_PluginDependencies::ActiveStateChanged(bool bActive)
{
}

void FFilter_PluginDependencies::SaveSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) const
{
}

void FFilter_PluginDependencies::LoadSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString)
{
}

#undef LOCTEXT_NAMESPACE