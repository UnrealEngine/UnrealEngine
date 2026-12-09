// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorUndoClient.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STreeView.h"

class FSpawnTabArgs;
class FTabManager;
class IDetailsView;
class ITableRow;
class SComboButton;
class SDockTab;
class SWindow;
class STableViewBase;
class STextBlock;
class UAudioPropertiesSheetAsset;
class USoundBase;
struct FPropertyChangedEvent;
struct FSlateBrush;

namespace AudioPropertiesSheetInheritanceTree
{
	enum class ENodeRelation : uint8
	{
		Ancestor,
		Selected,
		Descendant,
		Referencer
	};

	struct FTreeNode
	{
		FAssetData AssetData;
		ENodeRelation Relation = ENodeRelation::Descendant;
		TArray<TSharedPtr<FTreeNode>> Children;
	};

	using FTreeNodePtr = TSharedPtr<FTreeNode>;

	//One object referenced by a property value
	struct FPropertyReference
	{
		//Only the object name, the full path is in the tooltip
		FString ShortName;
		FString FullPath;

		//Valid when the reference is a Content Browser asset, to show a browse button
		FAssetData Asset;
	};

	//One row of the properties panel: a property of the selected asset and its value as text
	struct FPropertyListEntry
	{
		FText Name;
		FText Source;
		FText SourceToolTip;
		//True when the sound ignores its sheet for this property and applies its own value
		bool bIsLocalOverride = false;

		//Exported value text, used when the property holds no references
		FString Value;

		//For references, and arrays and sets of references, one line per referenced object
		bool bIsReferenceValue = false;
		TArray<FPropertyReference> References;

		//Same type icons as the property bag type selector, with a secondary icon for map values
		const FSlateBrush* TypeIcon = nullptr;
		FLinearColor TypeColor = FLinearColor::White;
		const FSlateBrush* SecondaryTypeIcon = nullptr;
		FLinearColor SecondaryTypeColor = FLinearColor::White;
	};

	using FPropertyListEntryPtr = TSharedPtr<FPropertyListEntry>;

	/*
	  * The asset registry records references per package. A reference found for the package
	  * belongs to this asset only when the asset is the only one in its package.
	*/
	bool IsOnlyAssetInPackage(const FAssetData& InAssetData);
}

DECLARE_DELEGATE_OneParam(FOnSelectedSheetChanged, const FAssetData& /*NewSheet*/);

/*
  * Shows the inheritance tree of a property sheet: its parent chain up to the root sheet,
  * all of its descendants, and the sound bases that reference any sheet in the tree.
*/
class SAudioPropertiesSheetInheritanceTreeWidget : public SCompoundWidget, public FSelfRegisteringEditorUndoClient
{
public:
	SLATE_BEGIN_ARGS(SAudioPropertiesSheetInheritanceTreeWidget) {}

		//The property sheet to show the inheritance tree of
		SLATE_ARGUMENT(FAssetData, SelectedSheet)

		/*
		  * The nomad tab that hosts this widget, which then docks the tree, properties, and details panels itself.
		  * Leave unset when an asset editor hosts the widget: the widget then shows only the tree panel,
		  * and the asset editor docks GetPropertiesPanel and GetDetailsPanel in its own tabs.
		*/
		SLATE_ARGUMENT(TSharedPtr<SDockTab>, OwnerTab)

		//The window of the owner tab, used for panels the user drags out of the tab
		SLATE_ARGUMENT(TSharedPtr<SWindow>, OwnerWindow)

		//Called when the shown sheet changes, for example after a re-center
		SLATE_EVENT(FOnSelectedSheetChanged, OnSelectedSheetChanged)
	SLATE_END_ARGS()

	virtual ~SAudioPropertiesSheetInheritanceTreeWidget() override;

	void Construct(const FArguments& InArgs);

	void SetSelectedSheet(const FAssetData& InSelectedSheet);
	const FAssetData& GetSelectedSheet() const { return SelectedSheet; }

	TSharedRef<SWidget> GetPropertiesPanel() const { return PropertiesPanelWidget.ToSharedRef(); }
	TSharedRef<SWidget> GetDetailsPanel() const { return DetailsPanelWidget.ToSharedRef(); }

	//~ Begin FEditorUndoClient
	//Undo and redo report no property name, so the tree rebuilds after every transaction to catch sheet and parent changes
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	//~ End FEditorUndoClient

private:
	using FSheetToChildrenMap = TMap<const UAudioPropertiesSheetAsset*, TArray<const UAudioPropertiesSheetAsset*>>;
	using FSheetToSoundsMap = TMap<const UAudioPropertiesSheetAsset*, TArray<const USoundBase*>>;

	TSharedRef<SWidget> GenerateSheetPickerWidget();
	TSharedRef<SWidget> GenerateOptionsWidget();
	TSharedRef<SWidget> GenerateTreeWidget();
	TSharedRef<SWidget> GeneratePropertyListWidget();
	TSharedRef<SWidget> GenerateDetailsWidget();
	TSharedRef<SDockTab> SpawnPanelTab(const FSpawnTabArgs& Args, FName InTabId);
	void UpdateSheetPickerComboText() const;

	//Properties panel
	void UpdatePropertyList(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& InItem);
	void RefreshPropertyList();
	void GatherSheetPropertyEntries(const UAudioPropertiesSheetAsset& InSheet);
	void GatherSoundPropertyEntries(const USoundBase& InSound);
	TSharedRef<ITableRow> OnGenerateRowForPropertyList(AudioPropertiesSheetInheritanceTree::FPropertyListEntryPtr InItem, const TSharedRef<STableViewBase>& OwnerTable);

	//Tree building
	void RebuildTree();
	void RequestDeferredRebuild();
	void ApplyFilter();
	AudioPropertiesSheetInheritanceTree::FTreeNodePtr FilterNodeRecursive(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& Node);
	void GatherLoadedRelations(FSheetToChildrenMap& OutLoadedChildren, FSheetToSoundsMap& OutLoadedReferencers) const;
	void AddDescendantNodes(AudioPropertiesSheetInheritanceTree::FTreeNode& Node, const UAudioPropertiesSheetAsset& Sheet, TSet<const UAudioPropertiesSheetAsset*>& VisitedSheets, const FSheetToChildrenMap& LoadedChildren, const FSheetToSoundsMap& LoadedReferencers) const;
	void AddReferencerNodes(AudioPropertiesSheetInheritanceTree::FTreeNode& Node, const UAudioPropertiesSheetAsset& Sheet, const FSheetToSoundsMap& LoadedReferencers) const;
	void ExpandNodeRecursive(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& Node);

	//Widgets callbacks
	TSharedRef<ITableRow> OnGenerateRowForTree(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, const TSharedRef<STableViewBase>& OwnerTable);
	void OnGetChildrenForTree(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, TArray<AudioPropertiesSheetInheritanceTree::FTreeNodePtr>& OutChildren);
	void OnTreeItemDoubleClicked(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem);
	void OnTreeSelectionChanged(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, ESelectInfo::Type InSelectInfo);
	TSharedPtr<SWidget> OnTreeContextMenuOpening();
	FText GetStatusText() const;
	void OnFilterTextChanged(const FText& InFilterText);

	//Asset browsing delegates
	void OnSheetAssetSelected(const FAssetData& InSelectedSheet);
	void OnSheetBrowseToButtonClicked() const;
	void OnSheetUseSelectedButtonClicked();
	void OpenAsset(FAssetData InAssetData) const;
	void BrowseToAsset(FAssetData InAssetData) const;

	void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent);

	//Assigns the sheet to the sounds in one undoable transaction, called when sounds are dropped onto a sheet row
	void AssignSheetToSounds(const FAssetData& InSheetData, const TArray<FAssetData>& InSoundDatas);

	//Auto-Select: follow the property sheet selected in the Content Browser
	void OnContentBrowserSelectionChanged(const TArray<FAssetData>& InSelectedAssets, bool bIsPrimaryBrowser);
	void SelectFirstSheetIn(const TArray<FAssetData>& InAssets);

	void RegisterExternalDelegates();
	FOnSelectedSheetChanged OnSelectedSheetChanged;

	//Asset registry events: rebuild when a sheet or a sound is created, deleted, or renamed
	void OnRegistryAssetChanged(const FAssetData& InAssetData);
	void OnRegistryAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);

	FAssetData SelectedSheet;
	bool bShowSoundBases = true;
	bool bAutoSelectFromContentBrowser = false;
	bool bRebuildPending = false;

	//The full tree, and the copy of it that the filter text leaves visible
	TArray<AudioPropertiesSheetInheritanceTree::FTreeNodePtr> RootNodes;
	AudioPropertiesSheetInheritanceTree::FTreeNodePtr SelectedNode;
	TArray<AudioPropertiesSheetInheritanceTree::FTreeNodePtr> FilteredRootNodes;
	AudioPropertiesSheetInheritanceTree::FTreeNodePtr FilteredSelectedNode;
	FText FilterText;

	//The asset the user selected in the tree, kept across rebuilds and filter changes
	FSoftObjectPath LastSelectedAssetPath;
	AudioPropertiesSheetInheritanceTree::FTreeNodePtr FilteredLastSelectedNode;

	//The asset selected in the tree, and the flat list of its properties
	TWeakObjectPtr<const UObject> ShownAsset;
	TArray<AudioPropertiesSheetInheritanceTree::FPropertyListEntryPtr> PropertyEntries;
	TSharedPtr<SListView<AudioPropertiesSheetInheritanceTree::FPropertyListEntryPtr>> PropertyListView;

	//Dockable panels inside the owner tab
	TSharedPtr<FTabManager> TabManager;
	TSharedPtr<SWidget> TreePanelWidget;
	TSharedPtr<SWidget> PropertiesPanelWidget;
	TSharedPtr<SWidget> DetailsPanelWidget;

	//Full details view of the object selected in the tree
	TSharedPtr<IDetailsView> DetailsView;

	TSharedPtr<STreeView<AudioPropertiesSheetInheritanceTree::FTreeNodePtr>> TreeView;

	TSharedPtr<SComboButton> SheetPickerComboButton;
	TSharedPtr<STextBlock> SheetPickerComboText;

	FDelegateHandle OnObjectPropertyChangedHandle;
	FDelegateHandle ContentBrowserSelectionChangedHandle;
	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;
	FDelegateHandle FilesLoadedHandle;
};
