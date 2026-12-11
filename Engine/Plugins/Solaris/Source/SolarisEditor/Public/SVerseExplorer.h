// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Views/STableRow.h"
#include "ISourceControlProvider.h"
#include "VerseWorkspaceFolder.h"

struct FVerseExplorerItem;
class SInlineEditableTextBlock;
namespace VerseExplorerForwarding { struct FMoveTree; }

// Delegate signatures for wiring to SolarisEditorModule
DECLARE_DELEGATE(FOnVerseFilesChanged);
DECLARE_DELEGATE(FOnVerseRebuildRequested);
DECLARE_DELEGATE_TwoParams(FOnNewVerseTemplateRequested, const FString& /*Directory*/, FString& /*OutFilePath*/);
DECLARE_DELEGATE(FOnInvalidateCachedPackages);
DECLARE_DELEGATE_ThreeParams(FOnVerseFileActivated, const FString& /*FilePath*/, int32 /*Line*/, int32 /*Column*/);

/**
 * VerseExplorer v2.0 — A self-contained Verse file explorer widget.
 *
 * Displays a hierarchical file tree of .verse and .vmodule files from the
 * Asset Registry and workspace package directories. Subscribes to AR events
 * directly and keeps itself up-to-date without external refresh calls.
 */
class SVerseExplorer : public SCompoundWidget
{
	friend struct FVerseExplorerAutomationAccess;

public:
	SLATE_BEGIN_ARGS(SVerseExplorer) {}
		/** Called after Verse files are created, moved or deleted, once the Asset Registry has been updated */
		SLATE_EVENT(FOnVerseFilesChanged, OnVerseFilesChanged)

		/** Called when user explicitly requests a Verse rebuild */
		SLATE_EVENT(FOnVerseRebuildRequested, OnRebuildRequested)

		/** Called when creating a new verse file — shows template picker, returns file path */
		SLATE_EVENT(FOnNewVerseTemplateRequested, OnNewTemplateRequested)

		/** Called to invalidate cached verse packages */
		SLATE_EVENT(FOnInvalidateCachedPackages, OnInvalidateCachedPackages)

		/** Called when the user double-clicks a file. Double-click does nothing while unbound. */
		SLATE_EVENT(FOnVerseFileActivated, OnFileActivated)
	SLATE_END_ARGS()

	SOLARISEDITOR_API void Construct(const FArguments& InArgs);
	SOLARISEDITOR_API virtual ~SVerseExplorer();

	// -- Public API called by SolarisEditorModule --

	/** Sets the project name displayed on the root tree item */
	SOLARISEDITOR_API void SetProjectName(const FString& InProjectName);

	/**
	 * Sets all workspace folders and triggers a full tree rebuild.
	 * Folders are stored in the order provided by the caller; ordering is the
	 * caller's responsibility (CSourceProjectWriter::GetWorkspaceDesc).
	 *
	 * @param InFolders     All workspace folders from WorkspaceDesc._Folders, in display order
	 * @param InContentDirs User content dir disk paths (determines editability)
	 */
	SOLARISEDITOR_API void SetWorkspaceFolders(
		const TArray<FVerseWorkspaceFolder>& InFolders,
		const TArray<FString>& InContentDirs);

	/** Returns the disk paths of all currently selected items */
	SOLARISEDITOR_API TArray<FString> GetSelectedItemPaths() const;

	/**
	 * Replaces what double-clicking a file does. Explorers built by ISolarisEditorModule::CreateVerseExplorer
	 * arrive bound to open the file in VS Code; call this to route activation somewhere else instead.
	 */
	SOLARISEDITOR_API void SetOnFileActivated(FOnVerseFileActivated InOnFileActivated);

private:
	// -- Tree building --

	/** Rebuild the entire tree from workspace folders */
	void RebuildTree();

	/** Build tree items for a single content directory root (uses Asset Registry) */
	TSharedPtr<FVerseExplorerItem> BuildTreeForContentDir(const FString& ContentDir);

	/** Find or create intermediate directory items along a path */
	TSharedPtr<FVerseExplorerItem> FindOrCreateDirectoryItem(
		const TSharedPtr<FVerseExplorerItem>& Root,
		const FString& RelativePath);

	/** Launch a background filesystem scan and splice discovered subdirectories and verse/vmodule files into the tree */
	void KickAsyncFilesystemScan(
		const TSharedPtr<FVerseExplorerItem>& FolderItem,
		const FString& DiskDir,
		const FString& PackagePath);

	struct FScannedFsNode
	{
		FString Name;
		FString DiskPath;
		FString PackagePath;
		bool bIsFolder = false;
		bool bIsModule = false;
		TArray<TUniquePtr<FScannedFsNode>> Children;
	};

	static void ScanFsEntriesRecursive(const FString& DiskDir, const FString& PackagePath, TArray<TUniquePtr<FScannedFsNode>>& Out);
	static void SpliceScannedNodesIntoTree(const TSharedPtr<FVerseExplorerItem>& Parent, const TArray<TUniquePtr<FScannedFsNode>>& Scanned);

	/** Mark read-only flags and sort children in a single recursive pass */
	void PostProcessTreeRecursive(const TSharedPtr<FVerseExplorerItem>& Item);

	// -- STreeView callbacks --

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FVerseExplorerItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnGetChildren(TSharedPtr<FVerseExplorerItem> Item, TArray<TSharedPtr<FVerseExplorerItem>>& OutChildren);
	void OnItemDoubleClicked(TSharedPtr<FVerseExplorerItem> Item);
	void OnExpansionChanged(TSharedPtr<FVerseExplorerItem> Item, bool bIsExpanded);
	TSharedPtr<SWidget> OnContextMenuOpening();

	// -- Drag and drop (copy or move items between folders) --

	FReply OnRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, TWeakPtr<FVerseExplorerItem> WeakItem);
	TOptional<EItemDropZone> OnRowCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FVerseExplorerItem> TargetItem);
	FReply OnRowAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FVerseExplorerItem> TargetItem);

	void DropMenu_Copy(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir);
	void DropMenu_Move(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir);
	/** Moves the item like DropMenu_Move, but offers to leave forwarding definitions behind, see RequestItemMove. */
	void DropMenu_MoveAndForward(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir);

	// -- Search & filter --

	void OnSearchTextChanged(const FText& InText);
	void OnSearchTextCommitted(const FText& InText, ETextCommit::Type CommitType);
	FText GetSearchText() const { return SearchText; }
	ECheckBoxState GetHideEmptyDirsCheckState() const;
	void OnHideEmptyDirsToggled(ECheckBoxState NewState);

	/** Returns true if the item should be shown given current search/filter state */
	bool PassesFilter(const TSharedPtr<FVerseExplorerItem>& Item) const;

	/** Returns true if the item or any descendant matches the search query */
	bool HasMatchingDescendant(const TSharedPtr<FVerseExplorerItem>& Item) const;

	/** Find the first item (file, module, or directory) matching the search query */
	TSharedPtr<FVerseExplorerItem> FindFirstMatchingItem(const TSharedPtr<FVerseExplorerItem>& Item) const;

	// -- Context menu actions --

	void ContextMenu_CreateVerseFile(TSharedPtr<FVerseExplorerItem> ParentItem);
	void ContextMenu_CreateModule(TSharedPtr<FVerseExplorerItem> ParentItem);
	void ContextMenu_Rename(TSharedPtr<FVerseExplorerItem> Item);
	/** Renames the folder like ContextMenu_Rename, but offers to leave forwarding definitions behind, see RequestItemMove. */
	void ContextMenu_RenameAndForward(TSharedPtr<FVerseExplorerItem> Item);
	void OnRenameCommitted(const FText& NewText, ETextCommit::Type CommitType, TWeakPtr<FVerseExplorerItem> WeakItem);
	void ContextMenu_Delete(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_OpenInFileExplorer(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_OpenWithDefaultEditor(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_CopyPath(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_ExpandAll(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_CollapseAll(TSharedPtr<FVerseExplorerItem> Item);

	/** Core rename logic without confirmation dialogs. Returns true on success. */
	bool ExecuteRename(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName);

	/** Disk path Item gets when renamed to NewName. Keeps extension. */
	static FString GetRenamedDiskPath(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName);

	/** Core move logic (no confirmation). Moves Item into DestDir. Returns true on success. */
	bool ExecuteMove(const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir);

	/** Core copy logic. Copies Item into DestDir. Returns true on success. */
	bool ExecuteCopy(const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir);

	/**
	 * User-initiated move or rename. Offers to leave forwarding definitions behind for moved Verse files whose plugin
	 * supports it, and asks for confirmation otherwise. Returns true if the item was moved.
	 */
	bool RequestItemMove(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewDiskPath);

	/**
	 * Moves the folder or file of Tree, which VerseExplorerForwarding::PrepareForwarding builds, to its new path like
	 * PerformItemMove, but only the folders and files in Tree, and leaves a forwarding file at the old path of each file
	 * with forwardable definitions. The folders are created at the new path and all files are checked out and copied to
	 * their new paths, then the old files are overwritten with their forwarding file or deleted, and old folders left empty
	 * are removed. Fails without changes on disk if the check-out fails, and without other changes if creating the folders
	 * or copying fails. An old file whose forwarding file can't be written is logged and deleted. Returns true on success.
	 */
	bool PerformItemMoveAndForward(const VerseExplorerForwarding::FMoveTree& Tree);

	/** Shared move primitive: disk move + source control + Asset Registry notify + OnVerseFilesChanged + tree rebuild. Returns true on success. */
	bool PerformItemMove(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewDiskPath);

	/** Appends the disk path of Item if it is a file, or of every file descendant if it is a directory. */
	static void CollectFilePaths(const TSharedPtr<FVerseExplorerItem>& Item, TArray<FString>& OutFilePaths);

	/** Updates the Asset Registry with the removed and added files, then fires OnVerseFilesChanged if any of them were Verse files. */
	void NotifyVerseFilesChanged(TConstArrayView<FString> RemovedFilePaths, TConstArrayView<FString> AddedFilePaths);

	/** Resolve a drop target to the directory the payload would be copied or moved into (a file resolves to its parent). */
	TSharedPtr<FVerseExplorerItem> ResolveDropTargetDir(const TSharedPtr<FVerseExplorerItem>& Target) const;

	/** Returns true if Source can be moved (or copied) into DestDir; otherwise sets OutReason. */
	bool CanMoveItemInto(const TSharedPtr<FVerseExplorerItem>& Source, const TSharedPtr<FVerseExplorerItem>& DestDir, FText& OutReason) const;

	/** Returns true if Item can be renamed to NewName, or can be renamed at all if NewName is empty; otherwise sets OutReason. */
	bool CanRenameItem(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName, FText& OutReason) const;

	/** Shows the "moving/renaming breaks Verse references" confirmation. Returns true if the user confirmed. */
	bool ConfirmVersePathBreakingChange();

	/** Core delete logic without confirmation dialogs. Returns true on success. */
	bool ExecuteDelete(const TSharedPtr<FVerseExplorerItem>& Item);

	/** Remove an item from its parent, notify AR, invalidate packages, fire OnVerseFilesChanged, and refresh tree */
	void NotifyItemRemoved(const TSharedPtr<FVerseExplorerItem>& Item);

	// -- SCC context menu actions --

	void ExecuteSCCOperation(const TSharedPtr<FVerseExplorerItem>& Item, const FSourceControlOperationRef& InOperation);
	void ContextMenu_SCCCheckout(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_SCCAdd(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_SCCDelete(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_SCCRevert(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_SCCDiff(TSharedPtr<FVerseExplorerItem> Item);
	void ContextMenu_SCCRefresh(TSharedPtr<FVerseExplorerItem> Item);

	// -- Asset Registry event handlers --

	void OnVerseFileAdded(FName FilePath);
	void OnVerseFileRemoved(FName FilePath);

	// -- Source control event handlers --

	void OnSourceControlStateChanged();
	void OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider);

	// -- Icon helpers --

	const FSlateBrush* GetIconForItem(const TSharedPtr<FVerseExplorerItem>& Item) const;
	const FSlateBrush* GetSCCIconForItem(const TSharedPtr<FVerseExplorerItem>& Item) const;

	// -- Expansion state --

	void RestoreExpansionState();
	void PersistExpansionStateToSettings();

	/** Recursively expand or collapse an item and all of its descendant directories */
	void SetExpansionRecursive(const TSharedPtr<FVerseExplorerItem>& Item, bool bExpanded);

	// -- Helpers --

	/** Get the disk path for a directory item (for file creation) */
	FString GetDiskPathForDirectory(const TSharedPtr<FVerseExplorerItem>& Item) const;

	/** Check if a path is under any of the project content dirs */
	bool IsPathInContentDirs(const FString& Path) const;

	// -- Members --

	/** The tree view widget */
	TSharedPtr<STreeView<TSharedPtr<FVerseExplorerItem>>> TreeView;

	/** Root items of the tree (one per content dir) */
	TArray<TSharedPtr<FVerseExplorerItem>> RootItems;

	/** All workspace folders to display (sorted: content dirs first, then digests) */
	TArray<FVerseWorkspaceFolder> WorkspaceFolders;

	/** User content directory disk paths (for sorting and editability checks) */
	TArray<FString> ContentDirs;

	/** Project name displayed on the root tree item */
	FString ProjectName;

	/** ProjectName applied by the last RebuildTree (used by SetWorkspaceFolders to detect no-op pushes) */
	FString LastBuiltProjectName;

	/** Current search filter text */
	FText SearchText;

	/** Whether to hide directories with no .verse descendants */
	bool bHideEmptyDirs = false;

	/** Expanded paths, ordered oldest-first by expansion; the source of truth restored across rebuilds */
	TArray<FName> ExpandedPaths;

	/** Maximum number of expanded paths persisted to settings; the newest are kept, older ones dropped */
	static constexpr int32 MaxPersistedExpandedPaths = 50;

	/** Whether expansion state has ever been saved (distinguishes first load from user-collapsed-everything) */
	bool bHasSavedExpansionState = false;

	/** True once the user has changed expansion state this session; gates the destructor disk write */
	bool bExpansionStateDirty = false;

	/** When true, expansion changes are transient (e.g. search auto-expand) and are not tracked for persistence */
	bool bSuppressExpansionPersist = false;

	/** Whether a deferred rebuild has been requested (from AR events) */
	bool bRebuildRequested = false;

	/** Timer handle for deferred rebuild */
	TSharedPtr<FActiveTimerHandle> RebuildTimerHandle;

	/** AR event delegate handles */
	FDelegateHandle OnVerseAddedHandle;
	FDelegateHandle OnVerseRemovedHandle;

	/** SCC delegate handles */
	FDelegateHandle SourceControlStateChangedHandle;
	FDelegateHandle SourceControlProviderChangedHandle;

	// -- Delegate storage --

	FOnVerseFilesChanged OnVerseFilesChanged;
	FOnVerseRebuildRequested OnRebuildRequested;
	FOnNewVerseTemplateRequested OnNewTemplateRequested;
	FOnInvalidateCachedPackages OnInvalidateCachedPackages;
	FOnVerseFileActivated OnFileActivated;

	/** Map from item path to inline editable text block for rename support */
	TMap<FName, TSharedPtr<SInlineEditableTextBlock>> InlineEditableTextBlocks;

	/**
	 * Whether the rename in progress was started by ContextMenu_RenameAndForward, so it goes through RequestItemMove when
	 * committed. The name field calls OnRenameCommitted for both kinds of rename alike.
	 */
	bool bForwardRename = false;
};
