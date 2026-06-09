// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"
#include "Input/Reply.h"
#include "Layout/Visibility.h"

class FDragDropEvent;
class FDragDropOperation;
struct FAssetData;
struct FGeometry;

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

		// IPropertyTypeCustomization interface
		virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
		virtual void CustomizeChildren(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

	private:
		// indices for SWidgetSwitcher
		static constexpr uint32 AssetPickerWidgetIndex = 0;
		static constexpr uint32 MultipleValuesWidgetIndex = 1;
		static constexpr uint32 TypeNameWidgetIndex = 2;
		
		void OnNodeDataChanged();

		// Drag and drop handling for Anim Node Desc Factory registered assets
		bool OnAllowBaseNodeAssetDrop(TSharedPtr<FDragDropOperation> DragDropOperation) const;
		FReply OnBaseNodeAssetDropped(const FGeometry& Geometry, const FDragDropEvent& DragDropEvent);

		// Set Node Desc from factory asset
		void SetBaseNodeFromAsset(UObject* Asset);
		
		// Base node type menu
		TSharedRef<class SWidget> MakeBaseNodeTypeMenu();
		void OnBaseNodeTypePicked(const UScriptStruct* InStruct);
		const struct FSlateBrush* GetBaseNodeTypeIcon() const;

		// Asset Copy/Paste support (right click on Asset Widget)
		bool CanCopyBaseNodeAsset() const;
		void OnCopyBaseNodeAsset() const;
		bool CanPasteBaseNodeAsset() const;
		void OnPasteBaseNodeAsset();
		TSharedRef<class SWidget> MakeBaseNodeAssetContextMenu();

		// Asset selector
		FString GetBaseNodeAssetPath() const;
		void OnBaseNodeAssetSelected(const FAssetData& AssetData);

		// Value-side widget switcher: selects asset picker / "Multiple Values" / node type name (asset-less types)
		int32 GetBaseNodeValueWidgetIndex() const;

		// Display name of the (uniformly) selected base node type, or empty if none/mixed
		FText GetBaseNodeTypeDisplayName() const;

		// Gets the base node asset path, but outputs "" and returns false in multi-select if there are different assets
		bool GetCommonBaseNodeAssetPath(FString& OutCommonPath) const;

		TSharedPtr<IPropertyHandle> DataListHandle;
		TSharedPtr<IPropertyUtilities> CachedUtils;

		// Owns the modifier list add/delete/reorder operations; kept alive for the lifetime of the panel
		TSharedPtr<FModifierListController> ModifierController;
	};
}
