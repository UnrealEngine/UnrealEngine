// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISceneOutlinerTreeItem.h"
#include "OutlinerEntryItem.h"
#include "UObject/SoftObjectPtr.h"

class UUAFRigVMAsset;

namespace UE::UAF::Editor
{

class IWorkspaceOutlinerItemDetails;

struct FOutlinerAssetItem : FOutlinerItem
{
	static const FSceneOutlinerTreeItemType Type;

	struct FItemData
	{
		const TSoftObjectPtr<UUAFRigVMAsset>& Asset;
		const int32 SortValue;
		const TArrayView<const FSoftObjectPath> ImplementedSharedVariablesPaths;
		const TOptional<bool> IsDirectReferenceAsset = {};
	};

	FOutlinerAssetItem(FSceneOutlinerTreeItemType InType, const FItemData& InItemData);
	FOutlinerAssetItem(const FItemData& InItemData) : FOutlinerAssetItem(Type, InItemData) {}
	virtual ~FOutlinerAssetItem() override = default;

	// Begin ISceneOutlinerTreeItem overrides
	virtual bool IsValid() const override;
	virtual FSceneOutlinerTreeItemID GetID() const override;
	virtual FString GetDisplayString() const override;
	virtual bool CanInteract() const override { return true; }
	virtual TSharedRef<SWidget> GenerateLabelWidget(ISceneOutliner& Outliner, const STableRow<FSceneOutlinerTreeItemPtr>& InRow) override;
	virtual FString GetPackageName() const override;
	// End ISceneOutlinerTreeItem overrides

	virtual FText GetToolTipText() const override;

	// Renames the item to the specified name
	virtual void Rename(const FText& InNewName) const override;

	// Validates the new item name
	virtual bool ValidateName(const FText& InNewName, FText& OutErrorMessage) const override;

	FReply OnSharedVariableWidgetMouseUp(const FGeometry&, const FPointerEvent& PointerEvent, const FSoftObjectPath ClickedSharedVariablesPath) const;
	FReply OnRemoveSharedVariable(const FSoftObjectPath ClickedSharedVariablesPath) const;

	// Soft ptr to the underlying asset, which may not be loaded yet
	TSoftObjectPtr<UUAFRigVMAsset> SoftAsset;

	TArray<const FSoftObjectPath> SharedVariableSourcePaths;

	// Unset for the export's own assets, otherwise whether one of them has a direct shared variables entry for this asset
	TOptional<bool> IsDirectReferenceAsset;

	TSharedPtr<class SOutlinerAssetLabel> AssetLabel;
};

}
