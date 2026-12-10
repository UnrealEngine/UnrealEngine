// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FTransactionObjectEvent;
class IDetailLayoutBuilder;
class IPropertyHandle;
class UFieldNotifyDataAsset;

/** Adds a material-instance style override checkbox to each inheritable property while a parent asset is set. */
class FFieldNotifyDataAssetDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	virtual ~FFieldNotifyDataAssetDetails() override;

	//~ Begin IDetailCustomization Interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization Interface

private:
	bool IsPropertyEditable(FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const;
	bool IsPropertyOverridden(FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const;
	void SetPropertyOverridden(bool bOverridden, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass);
	bool IsResetToParentVisible(TSharedPtr<IPropertyHandle> PropertyHandle, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const;
	void HandleResetToParent(TSharedPtr<IPropertyHandle> PropertyHandle, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass);

	/** True when a reset would change any selected asset's value for a nested row. Fills the values to write when asked. */
	bool GetNestedResetValues(const IPropertyHandle& PropertyHandle, TWeakObjectPtr<const UClass> OwnerClass, TArray<FString>* OutPerObjectValues) const;
	void HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent);

	FDelegateHandle ObjectTransactedHandle;
	FDelegateHandle ObjectPropertyChangedHandle;

	TWeakPtr<IDetailLayoutBuilder> WeakDetailBuilder;
	TArray<TWeakObjectPtr<UFieldNotifyDataAsset>> SelectedAssets;

	// Maps a property to the hidden inline toggle bool that its edit condition checkbox writes.
	TMap<FName, FName> InlineToggleByProperty;

	// Properties that keep their own edit condition, so the override checkbox never locks their rows.
	TSet<FName> PropertiesWithOwnEditCondition;

	struct FNestedResetVisibility
	{
		TWeakPtr<IPropertyHandle> Handle;
		uint64 LastUpdateFrame = 0;
		bool bVisible = false;
	};
	mutable TMap<const IPropertyHandle*, FNestedResetVisibility> NestedResetVisibilityCache;
	mutable uint64 LastNestedResetCachePruneFrame = 0;
};
