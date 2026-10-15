// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetScriptingUtils.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserDataSubsystem.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "IAssetTools.h"
#include "IContentBrowserDataModule.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/SoftObjectPath.h"

namespace AssetScriptingUtils
{
	EAssetAccess GetAssetAccess(const UObject& Asset, bool bRequireWritable)
	{
		const IAssetTools& AssetTools = IAssetTools::Get();
		if (!AssetTools.IsObjectPathAllowed(Asset.GetPathName()))
		{
			return EAssetAccess::PathNotAllowed;
		}
		// Visibility and writability only consult the class and package path, so registry tags are not needed
		const FAssetData AssetData(&Asset, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
		if (!AssetTools.IsAssetVisible(AssetData))
		{
			return EAssetAccess::NotVisible;
		}
		if (bRequireWritable && AssetTools.IsAssetReadOnly(AssetData))
		{
			return EAssetAccess::ReadOnly;
		}
		return EAssetAccess::Allowed;
	}

	EAssetAccess GetAssetAccess(const FSoftObjectPath& ObjectPath, bool bRequireWritable)
	{
		const IAssetTools& AssetTools = IAssetTools::Get();
		if (!AssetTools.IsObjectPathAllowed(ObjectPath.ToString()))
		{
			return EAssetAccess::PathNotAllowed;
		}
		const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(ObjectPath);
		if (AssetData.IsValid() && !AssetTools.IsAssetVisible(AssetData))
		{
			return EAssetAccess::NotVisible;
		}
		if (AssetData.IsValid() && bRequireWritable && AssetTools.IsAssetReadOnly(AssetData))
		{
			return EAssetAccess::ReadOnly;
		}
		return EAssetAccess::Allowed;
	}

	EAssetAccess GetNewAssetAccess(const FString& ObjectPath)
	{
		IAssetTools& AssetTools = IAssetTools::Get();
		const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
		if (!AssetTools.AllPassWritableFolderFilter({ PackageName }))
		{
			return EAssetAccess::ReadOnly;
		}
		if (!AssetTools.IsObjectPathAllowed(ObjectPath))
		{
			return EAssetAccess::PathNotAllowed;
		}
		if (!AssetTools.GetFolderPermissionList()->PassesStartsWithFilter(FPackageName::GetLongPackagePath(PackageName)))
		{
			return EAssetAccess::NotVisible;
		}
		return EAssetAccess::Allowed;
	}

	bool PassesAssetReferenceFilter(const UObject* ReferencingAsset, const FAssetData& ReferencedAsset, FText* OutFailureReason)
	{
		if (!GEditor)
		{
			return true;
		}
		FAssetReferenceFilterContext FilterContext;
		FilterContext.AddReferencingAsset(ReferencingAsset);
		const TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(FilterContext);
		return !Filter || Filter->PassesFilter(ReferencedAsset, OutFailureReason);
	}

	bool TryConvertToInternalPath(const FString& Path, FString& OutInternalPath)
	{
		OutInternalPath = Path;
		// A stray "//" left behind by collapsing ".." can dodge a permission list's exact-prefix match
		FPaths::RemoveDuplicateSlashes(OutInternalPath);
		// An uncollapsed ".." can hide a real mount boundary from the virtual path resolver below
		const bool bCollapsed = FPaths::CollapseRelativeDirectories(OutInternalPath);
		if (UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem())
		{
			FString InternalPath;
			if (ContentBrowserData->TryConvertVirtualPath(OutInternalPath, InternalPath) == EContentBrowserPathType::Internal)
			{
				OutInternalPath = MoveTemp(InternalPath);
			}
		}
		return bCollapsed;
	}

	FString ConvertToVirtualPath(const FString& InternalPath)
	{
		if (UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem())
		{
			FName VirtualPath;
			ContentBrowserData->ConvertInternalPathToVirtual(InternalPath, VirtualPath);
			if (!VirtualPath.IsNone())
			{
				return VirtualPath.ToString();
			}
		}
		return InternalPath;
	}
}
