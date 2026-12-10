// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SVerseExplorer.h"
#include "VerseExplorerItem.h"

#if WITH_AUTOMATION_WORKER

/**
 * Test access helper for SVerseExplorer.
 * Exposes private members and methods so automation tests can inspect
 * and drive the widget without modifying its public API.
 *
 * Methods that touch SVerseExplorer private members are declared here
 * and defined in VerseExplorerTestAccess.cpp (inside SolarisEditor module)
 * so they link correctly across DLL boundaries.
 */
struct FVerseExplorerAutomationAccess
{
	// -- State accessors --

	static SOLARISEDITOR_API TArray<TSharedPtr<FVerseExplorerItem>>& GetRootItems(SVerseExplorer& Explorer);
	static SOLARISEDITOR_API const TArray<FVerseWorkspaceFolder>& GetWorkspaceFolders(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API const TArray<FString>& GetContentDirs(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API const FText& GetSearchText(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API bool GetHideEmptyDirs(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API void SetHideEmptyDirs(SVerseExplorer& Explorer, bool bHide);
	static SOLARISEDITOR_API void SetSearchText(SVerseExplorer& Explorer, const FText& InText);
	static SOLARISEDITOR_API const FString& GetProjectName(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API const TArray<FName>& GetExpandedPaths(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API bool GetHasSavedExpansionState(const SVerseExplorer& Explorer);
	static SOLARISEDITOR_API void NotifyItemExpansionChanged(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> Item, bool bIsExpanded);
	static SOLARISEDITOR_API void RunFilesystemScan(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Folder, const FString& DiskDir, const FString& PackagePath);
	static SOLARISEDITOR_API bool IsItemExpandedInTreeView(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);

	// -- Method forwarders --

	static SOLARISEDITOR_API void RebuildTree(SVerseExplorer& Explorer);
	static SOLARISEDITOR_API bool PassesFilter(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);
	static SOLARISEDITOR_API bool HasMatchingDescendant(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);
	static SOLARISEDITOR_API TSharedPtr<FVerseExplorerItem> FindFirstMatchingItem(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);
	static SOLARISEDITOR_API bool IsPathInContentDirs(const SVerseExplorer& Explorer, const FString& Path);
	static SOLARISEDITOR_API TSharedPtr<FVerseExplorerItem> FindOrCreateDirectoryItem(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Root, const FString& RelativePath);
	static SOLARISEDITOR_API FString GetDiskPathForDirectory(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);

	// -- Context menu action forwarders --

	static SOLARISEDITOR_API void CreateVerseFile(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> ParentItem);
	static SOLARISEDITOR_API void CreateModule(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> ParentItem);
	static SOLARISEDITOR_API bool ExecuteRename(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName);
	static SOLARISEDITOR_API bool ExecuteMove(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir);
	static SOLARISEDITOR_API bool ExecuteCopy(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir);
	static SOLARISEDITOR_API bool CanMoveItemInto(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Source, const TSharedPtr<FVerseExplorerItem>& DestDir, FText& OutReason);
	static SOLARISEDITOR_API bool ExecuteDelete(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);
	static SOLARISEDITOR_API void NotifyItemRemoved(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item);
	static SOLARISEDITOR_API void CopyPath(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> Item);

	// -- Tree traversal helpers (no private member access, defined inline) --

	/** Find an item by display name anywhere in the tree */
	static TSharedPtr<FVerseExplorerItem> FindItemByDisplayName(
		const TSharedPtr<FVerseExplorerItem>& Root,
		const FString& DisplayName)
	{
		if (!Root.IsValid())
		{
			return nullptr;
		}
		if (Root->DisplayName == DisplayName)
		{
			return Root;
		}
		for (const TSharedPtr<FVerseExplorerItem>& Child : Root->Children)
		{
			TSharedPtr<FVerseExplorerItem> Found = FindItemByDisplayName(Child, DisplayName);
			if (Found.IsValid())
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Count all items in the tree (recursive) */
	static int32 CountItems(const TSharedPtr<FVerseExplorerItem>& Root)
	{
		if (!Root.IsValid())
		{
			return 0;
		}
		int32 Count = 1;
		for (const TSharedPtr<FVerseExplorerItem>& Child : Root->Children)
		{
			Count += CountItems(Child);
		}
		return Count;
	}

	/** Count file items in the tree (recursive) */
	static int32 CountFiles(const TSharedPtr<FVerseExplorerItem>& Root)
	{
		if (!Root.IsValid())
		{
			return 0;
		}
		int32 Count = Root->IsFile() ? 1 : 0;
		for (const TSharedPtr<FVerseExplorerItem>& Child : Root->Children)
		{
			Count += CountFiles(Child);
		}
		return Count;
	}
};

#endif // WITH_AUTOMATION_WORKER
