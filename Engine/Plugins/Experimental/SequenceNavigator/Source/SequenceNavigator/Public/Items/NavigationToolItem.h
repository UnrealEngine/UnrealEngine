// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Extensions/IColorExtension.h"
#include "Items/INavigationToolItem.h"
#include "Items/NavigationToolItemId.h"
#include "NavigationToolDefines.h"
#include "NavigationToolItemType.h"
#include "NavigationToolSettings.h"

#define UE_API SEQUENCENAVIGATOR_API

namespace UE::SequenceNavigator
{

class SNavigationToolTreeRow;

/** Base Implementation of INavigationToolItem */
class FNavigationToolItem
	: public INavigationToolItem
	, public IColorExtension
{
	friend class FNavigationTool;

public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolItem
		, INavigationToolItem
		, IColorExtension);

	DECLARE_DELEGATE_RetVal_OneParam(FNavigationToolSaveState*, FNavigationToolGetToolState, const FNavigationToolItemPtr /*InItem*/);

	UE_API FNavigationToolItem(INavigationTool& InTool, const FNavigationToolItemPtr& InParentItem);

	//~ Begin INavigationToolItem
	UE_API virtual INavigationTool& GetOwnerTool() const final override;
	UE_API virtual TSharedPtr<FNavigationToolProvider> GetProvider() const final override;
	UE_API virtual FNavigationToolSaveState* GetProviderSaveState() const override;
	UE_API virtual bool IsItemValid() const override;
	UE_API virtual void RefreshChildren() override;
	UE_API virtual void ResetChildren() override;
	virtual const TArray<FNavigationToolItemPtr>& GetChildren() const override { return Children; }
	UE_API virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	UE_API virtual void FindValidChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	UE_API virtual TArray<FNavigationToolItemPtr> FindPath(const TArray<FNavigationToolItemPtr>& InItems) const override;
	virtual TArray<FNavigationToolItemPtr>& GetChildrenMutable() override { return Children; }
	UE_API virtual IndexType GetChildIndex(const FNavigationToolItemPtr& ChildItem) const override;
	virtual bool ShouldSort() const override { return false; }
	UE_API virtual bool CanAddChild(const FNavigationToolItemPtr& InChild) const override;
	UE_API virtual bool AddChild(const FNavigationToolAddItemParams& InAddItemParams) override;
	UE_API virtual bool RemoveChild(const FNavigationToolRemoveItemParams& InRemoveItemParams) override;
	virtual FNavigationToolItemPtr GetParent() const override { return WeakParent.Pin(); }
	UE_API virtual void SetParent(FNavigationToolItemPtr InParent) override;
	virtual bool CanBeTopLevel() const override { return false; }
	virtual bool IsAllowedInTool() const override { return true; }
	virtual FText GetDisplayName() const override { return FText::GetEmpty(); }
	virtual FText GetClassName() const override { return FText::GetEmpty(); }
	UE_API virtual ENavigationToolItemViewMode GetSupportedViewModes(const INavigationToolView& InToolView) const override;
	UE_API virtual FNavigationToolItemId GetItemId() const override final;
	UE_API virtual FSlateColor GetItemLabelColor() const override;
	UE_API virtual FLinearColor GetItemTintColor() const override;
	UE_API virtual const FSlateBrush* GetIconBrush() const override;
	UE_API virtual FSlateColor GetIconColor() const override;
	UE_API virtual TSharedRef<SWidget> GenerateLabelWidget(const TSharedRef<SNavigationToolTreeRow>& InRow) override;
	virtual bool ShowVisibility() const override { return false; }
	virtual bool CanReceiveParentVisibilityPropagation() const override { return false; }
	virtual bool GetVisibility() const override { return false; }
	virtual bool CanAutoExpand() const override { return true; }
	virtual bool CanDelete() const override { return false; }
	UE_API virtual bool Delete() override;
	UE_API virtual void AddFlags(ENavigationToolItemFlags Flags) override;
	UE_API virtual void RemoveFlags(ENavigationToolItemFlags Flags) override;
	UE_API virtual bool HasAnyFlags(ENavigationToolItemFlags Flags) const override;
	UE_API virtual bool HasAllFlags(ENavigationToolItemFlags Flags) const override;
	virtual void SetFlags(ENavigationToolItemFlags InFlags) override { ItemFlags = InFlags; }
	virtual ENavigationToolItemFlags GetFlags() const override { return ItemFlags; }
	virtual TArray<FName> GetTags() const override { return TArray<FName>(); };
	UE_API virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	UE_API virtual FReply AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	virtual FOnRenameAction& OnRenameAction() override { return OnRenameActionDelegate; }
	virtual FOnExpansionChanged& OnExpansionChanged() override { return OnExpansionChangedDelegate; }
	UE_API virtual bool IsExpanded() const override;
	UE_API virtual void SetExpansion(const bool bInExpand) override;
	//~ End INavigationToolItem

	//~ Begin IColorExtension
	UE_API virtual TOptional<FColor> GetColor() const override;
	UE_API virtual void SetColor(const TOptional<FColor>& InColor) override;
	//~ End IColorExtension

protected:
	friend class INavigationTool;

	UE_API void SetProvider(const TWeakPtr<FNavigationToolProvider>& InWeakProvider);

	/** Gets the Item Id with the latest information (e.g. parent, object, etc)*/
	virtual FNavigationToolItemId CalculateItemId() const = 0;

	/** Sets the ItemId member var to what CalculateItemId returns */
	UE_API void RecalculateItemId();
	
	/** The actual implementation of putting the given Item under the Children array */
	UE_API void AddChildChecked(const FNavigationToolAddItemParams& InAddItemParams);

	/** The actual implementation of removing the given item from the Children array */
	UE_API bool RemoveChildChecked(const FNavigationToolRemoveItemParams& InRemoveItemParams);
	
	/** Careful handling of multiple children being detected and added to this item children array */
	UE_API void HandleNewSortableChildren(TArray<FNavigationToolItemPtr> InSortableChildren);

	/** Reference to the Owning Navigation Tool */
	INavigationTool& Tool;

	/** Tool provider that is responsible for the creation of this item */
	TWeakPtr<FNavigationToolProvider> WeakProvider;

	/** Weak pointer to the Parent Item. Can be null, but if valid, the Parent should have this item in the Children Array */
	FNavigationToolItemWeakPtr WeakParent;

	/** Array of Shared pointers to the Child Items. These Items should have their ParentWeak pointing to this item */
	TArray<FNavigationToolItemPtr> Children;

	/** Delegate for when Expansion changes in the Item */
	FOnExpansionChanged OnExpansionChangedDelegate;
	
	/** The delegate for renaming */
	FOnRenameAction OnRenameActionDelegate;

	/** The current flags set for this item */
	ENavigationToolItemFlags ItemFlags = ENavigationToolItemFlags::None;

	FNavigationToolItemId ItemId;
};

} // namespace UE::SequenceNavigator

#undef UE_API
