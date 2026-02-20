// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "CineAssemblySchema.h"
#include "Input/DragAndDrop.h"
#include "ISequencer.h"
#include "SNamingTokensEditableTextBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STreeView.h"

struct FPropertyAndParent;

struct ISchemaContentHierarchyTreeItem;
struct FSchemaContentHierarchyFolder;
struct FSchemaContentHierarchyAsset;

/** Mode that configures the UI based on the intended user interactions with the Cine Assembly Schema asset */
enum class ESchemaConfigMode : uint8
{
	CreateNew,
	Edit
};

/** Schema asset parameters describing a configured asset for the schema. */
struct FSchemaAssetParameters
{
	/** Name of the asset. */
	FString Name;

	/** Template object to use to create the asset. */
	FSoftObjectPath Template;
};

/** Row widget for the asset list view */
class SSchemaAssetTableRow : public STableRow<TSharedPtr<FSchemaAssetParameters>>
{
public:
	/** Editable text widget stored in this row to easily trigger edit mode */
	TSharedPtr<SNamingTokensEditableTextBox> TextBlock;
};

/** Drag and Drop operation to handle dragging schema assets and folders  */
class FSchemaAssetDragDrop : public FDragDropOperation
{
public:

	DRAG_DROP_OPERATOR_TYPE(FSchemaAssetDragDrop, FDragDropOperation)

	DECLARE_DELEGATE_OneParam(FOnDropNotHanlded, const FString&);

	FSchemaAssetDragDrop() = default;

	static TSharedRef<FSchemaAssetDragDrop> New(const FSchemaAssetParameters& InParameters);

	// Begin FDragDropOperation overrides
	virtual void OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent) override;
	virtual void OnDragged(const class FDragDropEvent& DragDropEvent) override;
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;
	// End FDragDropOperation overrides

	/** The source item being dragged. This could be null if the thing being dragged is from the Asset List (not the tree) */
	TSharedPtr<ISchemaContentHierarchyTreeItem> SourceTreeItem;

	/** The name of the item being displayed, used by the decorator and to name the new tree item that will get made when dropped */
	FString ItemName;

	/** Template object path. */
	FSoftObjectPath Template;

	/** Callback to handle the case where an item is dropped somewhere not on the tree view */
	FOnDropNotHanlded OnDropNotHandled;
};

/**
 * A window for configuring the properties of a UCineAssemblySchema
 */
class SCineAssemblySchemaWindow : public SCompoundWidget
{
public:
	SCineAssemblySchemaWindow() = default;
	~SCineAssemblySchemaWindow();

	SLATE_BEGIN_ARGS(SCineAssemblySchemaWindow) {}
	SLATE_END_ARGS()

	/** Widget construction, initialized with the path where a new schema asset will be created */
	void Construct(const FArguments& InArgs, const FString& InCreateAssetPath);

	/** Widget construction, initialized with the schema asset being edited */
	void Construct(const FArguments& InArgs, UCineAssemblySchema* InSchema);

	/**
	 * Widget construction, initialized with the GUID of the schema to be edited
	 * The widget will search the asset registry to find the schema asset with the matching GUID,
	 * and then update the widget contents accordingly.
	 */
	void Construct(const FArguments& InArgs, FGuid InSchemaGuid);

	/** Returns the name of the schema asset being edited */
	FString GetSchemaName();

	/** Searches the asset registry for a Cine Assembly Schema matching the input ID and updates the UI */
	void FindSchema(FGuid SchemaID);

	/** Callback to cleanup this widget when the containing window is closed */
	void OnWindowClosed(const TSharedRef<SWindow>& InWindow);

private:
	/** Constructs the main UI for the widget */
	TSharedRef<SWidget> BuildUI();

	/** Creates the panel that displays the tab menu */
	TSharedRef<SWidget> MakeMenuPanel();

	/** Creates the panel that displays the content for each tab */
	TSharedRef<SWidget> MakeContentPanel();

	/** Creates the buttons on the bottom of the window */
	TSharedRef<SWidget> MakeButtonsPanel();

	/** Creates the content for the Details tab */
	TSharedRef<SWidget> MakeDetailsTabContent();

	/** Creates the content for the Metadata tab */
	TSharedRef<SWidget> MakeMetadataTabContent();

	/** Creates the content for the Hierarchy tab */
	TSharedRef<SWidget> MakeHierarchyTabContent();

	/** Creates the content for the Details and Data tabs (metadata properties are only shown in the Data tab) */
	TSharedRef<SWidget> MakeDetailsWidget(bool bShowMetadata);

	/** Returns true if a schema already exists with the input name */
	bool DoesSchemaExistWithName(const FString& SchemaName) const;

	/** Validates the user input text for the schema name */
	bool ValidateSchemaName(const FText& InText, FText& OutErrorMessage) const;

	/** Filter used by the Details Views to determine which schema properties to display */
	bool IsPropertyVisible(const FPropertyAndParent& PropertyAndParent, bool bShowMetadata);

	/** Closes the window and indicates that a new asset should be created by the asset factory */
	FReply OnCreateAssetClicked();

	/** Closes the window and indicates that no assets should be created by the asset factory */
	FReply OnCancelClicked();

	/** Adds a new entry to the asset list view */
	FReply OnAddAssetClicked();

	/** Adds a new folder item to the content tree view */
	FReply OnAddFolderClicked();

	/** Generates a row in the asset list view */
	TSharedRef<ITableRow> OnGenerateAssetRow(TSharedPtr<FSchemaAssetParameters> InItem, const TSharedRef<STableViewBase>& OwnerTable);

	/** Callback when the asset list view rebuilds itself, used to make the textbox in the most recently added row editable */
	void OnAssetListRebuilt();

	/** Create the context menu when the asset list view is right-clicked */
	TSharedPtr<SWidget> MakeAssetListContextMenu();

	/** Handles key presses on the asset list */
	FReply OnAssetListKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);

	/** Generates the row widget for an entry in the tree view */
	TSharedRef<ITableRow> OnGenerateTreeRow(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem, const TSharedRef<STableViewBase>& OwnerTable);

	/** Gets the children of the input tree view item to build additional tree rows */
	void OnGetChildren(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem, TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>>& OutNodes);

	/** Callback to get the display name of the input tree item */
	FText GetTreeItemDisplayName(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem) const;

	/** Callback to get the Template object path of the input tree item */
	FString GetTemplateObjectPath(TSharedPtr<FSchemaContentHierarchyAsset> AssetItem) const;

	/** Callback when the content tree view rebuilds itself, used to make the textbox in the most recently added row editable */
	void OnTreeItemsRebuilt();

	/** Create the context menu when the content tree view is right-clicked */
	TSharedPtr<SWidget> MakeContentTreeContextMenu();

	/** Handles double clicks on the tree view to rename the item */
	void OnTreeViewDoubleClick(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem);

	/** Handles key presses on the tree view */
	FReply OnTreeViewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);

	/** Build the content tree from the list of folders and assets saved in the schema properties */
	void InitializeContentTree();

	/** Recursively expands every folder in the tree view */
	void ExpandTreeRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem) const;

	/** Recursively get the path of every folder item in the tree view */
	void GetFolderListRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, TArray<FString>& OutFolderList) const;

	/** Recursively find every asset item in the content hierarchy tree */
	void GetAssetListRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, TArray<TSharedPtr<FSchemaContentHierarchyAsset>>& OutAssetList) const;

	/** Returns the folder in the tree whose path matches the input path */
	TSharedPtr<FSchemaContentHierarchyFolder> FindFolderByPathRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, const FString& FolderPath) const;

	/** Modifies the path of the input folder item and all of its children (recursively) with the input new path */
	void SetChildrenPathRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, const FString& NewPath);

	/** Finds the row for the input item and puts its textblock into edit mode */
	void EnterEditMode(TSharedPtr<FSchemaAssetParameters> ItemToRename);

	/** Renames the tree item, and updates the paths of all of its children */
	void OnTreeItemTextCommitted(const FText& InText, ETextCommit::Type InCommitType, TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem);

	/** Updates the Template object of the given tree item. */
	void OnTreeItemTemplateChanged(const FAssetData& InAssetData, TSharedPtr<FSchemaContentHierarchyAsset> AssetItem);

	/** Callback when one of the properties of the schema being configured changes */
	void OnSchemaPropertiesChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/** Validate the text entered by the user to ensure it will be a valid asset name */
	bool ValidateAssetName(const FText& InText, FText& OutErrorMessage) const;

	/** Validate the text entered by the user to ensure it will be a valid folder name */
	bool ValidateFolderName(const FText& InText, FText& OutErrorMessage, TSharedPtr<FSchemaContentHierarchyFolder> FolderItem) const;

	/** Remove the input item from the asset list */
	void DeleteAssetItem(TSharedPtr<FSchemaAssetParameters> InItem);

	/** Remove the input item and its children from the tree view */
	void DeleteTreeItem(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem);

	/** Removes an asset item from the tree view, and from the template sequence */
	void DeleteAssetItem(TSharedPtr<FSchemaContentHierarchyAsset> AssetItem);

	/** Removes a folder and all of its children from the tree view */
	void DeleteFolderItem(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem);

	/** Begins a drag and drop event to drag an item out of the asset list view */
	FReply OnAssetRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	/** Begins a drag and drop event to drag an item out of the content tree view */
	FReply OnTreeRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	/** Callback when an item is dropped onto a folder in the content tree view to add it to the children of that row */
	FReply OnTreeRowAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, TSharedPtr<ISchemaContentHierarchyTreeItem> InItem);

	/** Generates a unique folder path name, assuming the input folder will be the parent folder */
	FString MakeUniqueFolderPath(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem);

	/** Returns true if the input parent folder, or any of its child folders, contains in the input asset item */
	bool ContainsRecursive(TSharedPtr<FSchemaContentHierarchyFolder> InParentFolder, TSharedPtr<FSchemaContentHierarchyAsset> InAssetItem);

	/** Update the list of folders to create from the current set in the tree view */
	void UpdateFolderList();

	/** Callback when an actor is added to the template sequence, used to remove the actor(s) from the binding */
	void OnActorAddedToSequencer(AActor* InActor, const FGuid InBinding);

	/** Callback whenever MovieScene data in the template sequence is changed */
	void OnMovieSceneDataChanged(EMovieSceneDataChangeType InChangeType);

	/** Add/delete asset items from the content hierarchy tree based on the SubAssembly sections in the TemplateSequence MovieScene */
	void UpdateContentHierarchyAssets();

	/** Extends the sequencer widget's toolbar */
	void AddSequencerToolbarExtension(FToolBarBuilder& Builder);

	/** Extends the Sequencer Toolbar with custom entries for this specific Sequencer */
	void ExtendSequencerToolbarBaseCommands(FToolBarBuilder& Builder);

	/** Returns the visibility of the display rate warning toolbar widget */
	EVisibility GetDisplayRateWarningVisibility() const;

	/** Cached content browser settings, used to restore defaults when closing the window */
	bool bShowEngineContentCached = false;
	bool bShowPluginContentCached = false;

private:
	/** Switcher that controls which menu tab is currently visible */
	TSharedPtr<SWidgetSwitcher> MenuTabSwitcher;

	/** Switcher that controls which tab widget in the Asset Tab is currently visible */
	TSharedPtr<SWidgetSwitcher> AssetTabSwitcher;

	/** Transient object used only by this UI to configure the properties of the new asset that will get created by the factory */
	TStrongObjectPtr<UCineAssemblySchema> SchemaToConfigure = nullptr;

	/** Mode that configures the UI based on the intended user interactions with the Cine Assembly schema asset */
	ESchemaConfigMode Mode = ESchemaConfigMode::CreateNew;

	/** The root path where the configured schema will be created */
	FString CreateAssetPath;

	/** List items sources for the asset list view */
	TArray<TSharedPtr<FSchemaAssetParameters>> AssetListItems;

	/** List view of assets that will be associate with the schema */
	TSharedPtr<SListView<TSharedPtr<FSchemaAssetParameters>>> AssetListView;

	/** Items source for the tree view */
	TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>> TreeItems;

	/** The root folder in the tree view */
	TSharedPtr<FSchemaContentHierarchyFolder> RootFolder;

	/** An item representing where the top-level assembly should be created */
	TSharedPtr<FSchemaContentHierarchyAsset> TopLevelAssemblyItem;

	/** The tree view of content folders and assets for this schema */
	TSharedPtr<STreeView<TSharedPtr<ISchemaContentHierarchyTreeItem>>> TreeView;

	/** The mostly recently added tree item, used to allow the user to immediately rename the item after the tree view updates to show it */
	TSharedPtr<ISchemaContentHierarchyTreeItem> MostRecentlyAddedItem;

	/** The sequencer used to display / edit the template sequence */
	TSharedPtr<ISequencer> Sequencer;
};
