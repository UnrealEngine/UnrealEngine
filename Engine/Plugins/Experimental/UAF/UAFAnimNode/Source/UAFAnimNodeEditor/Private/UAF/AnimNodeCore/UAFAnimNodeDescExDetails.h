// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ContentBrowserDelegates.h"
#include "IPropertyTypeCustomization.h"
#include "Input/Reply.h"
#include "Layout/Visibility.h"

class FAssetThumbnail;
class FDragDropEvent;
class FDragDropOperation;
class FMenuBuilder;
class IAssetReferenceFilter;
struct FAssetData;
struct FGeometry;
struct FPointerEvent;
enum class ECheckBoxState : uint8;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::AnimNodeEditor
{
	class FModifierListController;

	class FUAFAnimNodeDescExDetails : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance()
		{
			return MakeShareable(new FUAFAnimNodeDescExDetails());
		}
		
		static TSharedRef<IPropertyTypeCustomization> MakeInstance(const TWeakPtr<UE::Workspace::IWorkspaceEditor>& InWeakWorkspaceEditor)
		{
			return MakeShareable(new FUAFAnimNodeDescExDetails(InWeakWorkspaceEditor));
		}

		// IPropertyTypeCustomization interface
		virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
		virtual void CustomizeChildren(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

	private:
		FUAFAnimNodeDescExDetails() = default;
		explicit FUAFAnimNodeDescExDetails(const TWeakPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditorWeak);
		void OnNodeDataChanged();

		// Drag and drop handling for Anim Node Desc Factory registered assets
		bool OnAllowBaseNodeAssetDrop(TSharedPtr<FDragDropOperation> DragDropOperation) const;
		FReply OnBaseNodeAssetDropped(const FGeometry& Geometry, const FDragDropEvent& DragDropEvent);

		// Set Node Desc from factory asset
		void SetBaseNodeFromAsset(UObject* Asset);

		// Base node selector dropdown: registered assets plus an "Other Nodes" submenu of asset-less node types
		TSharedRef<class SWidget> MakeBaseNodeSelectorMenu();
		void BuildOtherNodesSubMenu(FMenuBuilder& MenuBuilder);
		TSharedRef<class SWidget> MakeBaseNodeAssetPickerWidget();
		void OnBaseNodeTypePicked(const UScriptStruct* InStruct);
		void OnClearBaseNode();

		// Asset-type quick-filter buttons shown above the asset picker
		TSharedRef<class SWidget> MakeAssetTypeFilterBar();
		void OnAssetTypeFilterToggled(const UClass* AssetClass, ECheckBoxState NewState);
		void OnRecentFilterToggled(ECheckBoxState NewState);
		void ApplyBaseNodeAssetTypeFilter();

		// Package names of the editor's recently-opened assets, backing the "Recent" quick filter
		TArray<FName> GetRecentAssetPackageNames() const;

		// Asset Copy/Paste support (right click on the selector)
		bool CanCopyBaseNodeAsset() const;
		void OnCopyBaseNodeAsset() const;
		bool CanPasteBaseNodeAsset() const;
		void OnPasteBaseNodeAsset();
		TSharedRef<class SWidget> MakeBaseNodeAssetContextMenu();

		// Asset selection from the embedded content-browser picker
		void OnBaseNodeAssetPicked(const FAssetData& AssetData);
		void OnBaseNodeAssetEnterPressed(const TArray<FAssetData>& SelectedAssets);

		// Value-widget thumbnail: index 0 shows the asset thumbnail, index 1 the node type's struct icon
		int32 GetBaseNodeThumbnailWidgetIndex() const;
		const struct FSlateBrush* GetBaseNodeStructIcon() const;
		const struct FSlateBrush* GetBaseNodeThumbnailBorder() const;
		FReply OnBaseNodeThumbnailDoubleClick(const FGeometry& Geometry, const FPointerEvent& MouseEvent);

		// Content-browser action buttons (Use Selected / Browse To)
		bool IsBaseNodeAssetSelected() const;
		bool IsNonAssetNodeSelected() const;
		bool CanUseSelectedBaseNodeAsset() const;
		void OnUseSelectedBaseNodeAsset();
		void OnBrowseToBaseNodeAsset();

		// Resolves the (uniform) selected base node type, or null when empty or the selection's types differ
		const UScriptStruct* GetUniformBaseNodeStruct() const;

		// Selector button text label (asset name / type name / placeholder)
		FText GetBaseNodeButtonText() const;

		// Gets the base node asset path, but outputs "" and returns false in multi-select if there are different assets
		bool GetCommonBaseNodeAssetPath(FString& OutCommonPath) const;

		// Resolves the (uniform) base node asset as FAssetData; outputs invalid data and returns false if assets differ
		bool GetCommonBaseNodeAssetData(FAssetData& OutAssetData) const;

		TSharedPtr<IPropertyHandle> DataListHandle;
		TSharedPtr<IPropertyUtilities> CachedUtils;

		// Filters selectable/droppable assets to those legally referenceable from the owning asset; cached because the
		// asset picker is rebuilt each time the selector dropdown opens
		TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter;

		// Thumbnail for the currently-selected base node asset, shown on the value widget
		TSharedPtr<FAssetThumbnail> BaseNodeThumbnail;

		// The thumbnail's inner border; its hover state drives the rounded border overlay brush
		TSharedPtr<class SBorder> BaseNodeThumbnailBorder;

		// Bound by the asset picker so the asset-type buttons can replace its class filter at runtime
		FSetARFilterDelegate SetBaseNodeAssetFilter;

		// Asset class the quick-filter buttons are currently narrowed to (null = show all valid base node assets)
		TWeakObjectPtr<const UClass> ActiveAssetTypeFilter;

		// True while the "Recent" quick filter is active (mutually exclusive with the asset-type buttons)
		bool bRecentFilterActive = false;

		// Owns the modifier list add/delete/reorder operations; kept alive for the lifetime of the panel
		TSharedPtr<FModifierListController> ModifierController;
		
		// The workspace editor hosting this details panel, if any.
		TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
	};
}
