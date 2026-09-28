// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetVisibilityFilter.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserDataSubsystem.h"
#include "CoreGlobals.h"
#include "IAssetTools.h"
#include "IContentBrowserDataModule.h"
#include "IContentBrowserSingleton.h"

namespace UE::SemanticSearch
{

TSharedRef<const FAssetVisibilityFilter> FAssetVisibilityFilter::Capture()
{
	check(IsInGameThread());

	TSharedRef<FAssetVisibilityFilter> Filter = MakeShared<FAssetVisibilityFilter>();

	// Commandlets, such as the DDC-populating index commandlet, have no editor user to restrict.
	if (IsRunningCommandlet())
	{
		return Filter;
	}

	// The copies keep any enable-filter delegates registered on these lists, and IsVisible would run
	// them on the caller's thread. None of these lists has one; hosts register them on CreateAsset.
	IAssetTools& AssetTools = IAssetTools::Get();
	IContentBrowserSingleton& ContentBrowser = IContentBrowserSingleton::Get();
	Filter->ClassPermissions = *AssetTools.GetAssetClassPathPermissionList(EAssetClassAction::ViewAsset);
	Filter->FolderPermissions = *AssetTools.GetFolderPermissionList();
	Filter->ShowPrivateContent = *ContentBrowser.GetShowPrivateContentPermissionList();
	Filter->ShowEpicInternalContent = *ContentBrowser.GetShowEpicInternalContentPermissionList();

	Filter->bUnrestricted = !Filter->ClassPermissions.HasFiltering()
		&& !Filter->FolderPermissions.HasFiltering()
		&& !Filter->ShowPrivateContent.HasFiltering()
		&& !Filter->ShowEpicInternalContent.HasFiltering();

	if (Filter->FolderPermissions.HasFiltering())
	{
		// Same test as IAssetTools::IsAssetVisible: an asset is visible if an alias's folder is.
		if (UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem())
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			ContentBrowserData->EnumerateAliases(
				[&Filter](const FSoftObjectPath& SourcePath, const FContentBrowserItemPath& Alias)
				{
					FNameBuilder AliasPath(Alias.GetInternalPathName());
					FStringView AliasPackagePath = AliasPath.ToView();
					int32 LastSlashIndex = INDEX_NONE;
					if (AliasPackagePath.FindLastChar(TEXT('/'), LastSlashIndex))
					{
						AliasPackagePath.LeftInline(LastSlashIndex);
						if (Filter->FolderPermissions.PassesStartsWithFilter(AliasPackagePath))
						{
							Filter->VisibleThroughAlias.Add(SourcePath);
						}
					}
				});
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		}
	}

	return Filter;
}

bool FAssetVisibilityFilter::IsVisible(const FAssetData& AssetData) const
{
	if (bUnrestricted)
	{
		return true;
	}

	TStringBuilder<256> ClassPath;
	AssetData.AssetClassPath.AppendString(ClassPath);
	if (!ClassPermissions.PassesFilter(ClassPath.ToView()))
	{
		return false;
	}

	if (!FolderPermissions.PassesStartsWithFilter(AssetData.PackagePath)
		&& !VisibleThroughAlias.Contains(AssetData.GetSoftObjectPath()))
	{
		return false;
	}

	// IAssetTools::IsAssetVisible ignores access specifiers, so apply the same rules as
	// IContentBrowserSingleton::IsAssetAccessible.
	const EAssetAccessSpecifier AccessSpecifier = AssetData.GetAssetAccessSpecifier();
	if (AccessSpecifier == EAssetAccessSpecifier::Public)
	{
		return true;
	}

	FNameBuilder PackageName(AssetData.PackageName);
	const bool bPassesPrivate = ShowPrivateContent.PassesStartsWithFilter(PackageName);
	if (AccessSpecifier == EAssetAccessSpecifier::EpicInternal)
	{
		return (ShowPrivateContent.HasFiltering() && bPassesPrivate)
			|| ShowEpicInternalContent.PassesStartsWithFilter(PackageName);
	}
	return bPassesPrivate;
}

}
