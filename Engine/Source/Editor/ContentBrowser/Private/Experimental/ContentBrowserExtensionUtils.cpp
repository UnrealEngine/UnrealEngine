// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/ContentBrowserExtensionUtils.h"
#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserUtils.h"
#include "CollectionViewUtils.h"
#include "ContentBrowserItemPath.h"
#include "IContentBrowserDataModule.h"

namespace UE::Editor::ContentBrowser::ExtensionUtils
{
	TOptional<FLinearColor> GetFolderColor(const FContentBrowserItemPath& FolderPath)
	{
		TSharedPtr<ICollectionContainer> CollectionContainer;
		FName CollectionName;
		ECollectionShareType::Type CollectionFolderShareType = ECollectionShareType::CST_All;

		if (ContentBrowserUtils::IsCollectionPath(FolderPath.GetVirtualPathString(), &CollectionContainer , &CollectionName, &CollectionFolderShareType))
		{
			if (TOptional<FLinearColor> Color = CollectionViewUtils::GetCustomColor(CollectionContainer.Get(), CollectionName, CollectionFolderShareType))
			{
				return Color;
			}
		}

		return ContentBrowserUtils::GetPathColor(FolderPath.GetInternalPathString());
	}
	
	TOptional<FLinearColor> GetFolderColor(const FName& FolderPath)
	{
		const FContentBrowserItemPath ItemPath(FolderPath, EContentBrowserPathType::Internal);
		return GetFolderColor(ItemPath);
	}

	void SetFolderColor(const FName& FolderPath, const FLinearColor& FolderColor)
	{
		ContentBrowserUtils::SetPathColor(FolderPath.ToString(), FolderColor);
	}
}
