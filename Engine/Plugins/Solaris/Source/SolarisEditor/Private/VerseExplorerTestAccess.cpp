// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseExplorerTestAccess.h"

#if WITH_AUTOMATION_WORKER

TArray<TSharedPtr<FVerseExplorerItem>>& FVerseExplorerAutomationAccess::GetRootItems(SVerseExplorer& Explorer)
{
	return Explorer.RootItems;
}

const TArray<FVerseWorkspaceFolder>& FVerseExplorerAutomationAccess::GetWorkspaceFolders(const SVerseExplorer& Explorer)
{
	return Explorer.WorkspaceFolders;
}

const TArray<FString>& FVerseExplorerAutomationAccess::GetContentDirs(const SVerseExplorer& Explorer)
{
	return Explorer.ContentDirs;
}

const FText& FVerseExplorerAutomationAccess::GetSearchText(const SVerseExplorer& Explorer)
{
	return Explorer.SearchText;
}

bool FVerseExplorerAutomationAccess::GetHideEmptyDirs(const SVerseExplorer& Explorer)
{
	return Explorer.bHideEmptyDirs;
}

void FVerseExplorerAutomationAccess::SetHideEmptyDirs(SVerseExplorer& Explorer, bool bHide)
{
	Explorer.bHideEmptyDirs = bHide;
}

void FVerseExplorerAutomationAccess::SetSearchText(SVerseExplorer& Explorer, const FText& InText)
{
	Explorer.SearchText = InText;
}

const FString& FVerseExplorerAutomationAccess::GetProjectName(const SVerseExplorer& Explorer)
{
	return Explorer.ProjectName;
}

const TArray<FName>& FVerseExplorerAutomationAccess::GetExpandedPaths(const SVerseExplorer& Explorer)
{
	return Explorer.ExpandedPaths;
}

bool FVerseExplorerAutomationAccess::GetHasSavedExpansionState(const SVerseExplorer& Explorer)
{
	return Explorer.bHasSavedExpansionState;
}

void FVerseExplorerAutomationAccess::NotifyItemExpansionChanged(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> Item, bool bIsExpanded)
{
	Explorer.OnExpansionChanged(Item, bIsExpanded);
}

void FVerseExplorerAutomationAccess::RunFilesystemScan(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Folder, const FString& DiskDir, const FString& PackagePath)
{
	if (!Folder.IsValid())
	{
		return;
	}

	TArray<TUniquePtr<SVerseExplorer::FScannedFsNode>> ScannedNodes;
	SVerseExplorer::ScanFsEntriesRecursive(DiskDir, PackagePath, ScannedNodes);
	SVerseExplorer::SpliceScannedNodesIntoTree(Folder, ScannedNodes);
	Explorer.PostProcessTreeRecursive(Folder);
}

bool FVerseExplorerAutomationAccess::IsItemExpandedInTreeView(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.TreeView.IsValid() && Item.IsValid() && Explorer.TreeView->IsItemExpanded(Item);
}

void FVerseExplorerAutomationAccess::RebuildTree(SVerseExplorer& Explorer)
{
	Explorer.RebuildTree();
}

bool FVerseExplorerAutomationAccess::PassesFilter(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.PassesFilter(Item);
}

bool FVerseExplorerAutomationAccess::HasMatchingDescendant(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.HasMatchingDescendant(Item);
}

TSharedPtr<FVerseExplorerItem> FVerseExplorerAutomationAccess::FindFirstMatchingItem(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.FindFirstMatchingItem(Item);
}

bool FVerseExplorerAutomationAccess::IsPathInContentDirs(const SVerseExplorer& Explorer, const FString& Path)
{
	return Explorer.IsPathInContentDirs(Path);
}

TSharedPtr<FVerseExplorerItem> FVerseExplorerAutomationAccess::FindOrCreateDirectoryItem(
	SVerseExplorer& Explorer,
	const TSharedPtr<FVerseExplorerItem>& Root,
	const FString& RelativePath)
{
	return Explorer.FindOrCreateDirectoryItem(Root, RelativePath);
}

FString FVerseExplorerAutomationAccess::GetDiskPathForDirectory(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.GetDiskPathForDirectory(Item);
}

void FVerseExplorerAutomationAccess::CreateVerseFile(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> ParentItem)
{
	Explorer.ContextMenu_CreateVerseFile(ParentItem);
}

void FVerseExplorerAutomationAccess::CreateModule(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> ParentItem)
{
	Explorer.ContextMenu_CreateModule(ParentItem);
}

bool FVerseExplorerAutomationAccess::ExecuteRename(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName)
{
	return Explorer.ExecuteRename(Item, NewName);
}

bool FVerseExplorerAutomationAccess::ExecuteMove(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir)
{
	return Explorer.ExecuteMove(Item, DestDir);
}

bool FVerseExplorerAutomationAccess::ExecuteCopy(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir)
{
	return Explorer.ExecuteCopy(Item, DestDir);
}

bool FVerseExplorerAutomationAccess::CanMoveItemInto(const SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Source, const TSharedPtr<FVerseExplorerItem>& DestDir, FText& OutReason)
{
	return Explorer.CanMoveItemInto(Source, DestDir, OutReason);
}

bool FVerseExplorerAutomationAccess::ExecuteDelete(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	return Explorer.ExecuteDelete(Item);
}

void FVerseExplorerAutomationAccess::NotifyItemRemoved(SVerseExplorer& Explorer, const TSharedPtr<FVerseExplorerItem>& Item)
{
	Explorer.NotifyItemRemoved(Item);
}

void FVerseExplorerAutomationAccess::CopyPath(SVerseExplorer& Explorer, TSharedPtr<FVerseExplorerItem> Item)
{
	Explorer.ContextMenu_CopyPath(Item);
}

#endif // WITH_AUTOMATION_WORKER
