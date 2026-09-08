// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"

class FObjectProperty;
class IPropertyHandle;
class UClass;

namespace verse
{
	class asset;
}

class FVerseAssetCustomizationBase : public IPropertyTypeCustomization
{
protected:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	/**
	 * Determines which verse::asset classes this property accepts. Resets both outputs.
	 */
	virtual void GetSupportedVerseAssetClasses(
		const FObjectProperty* ObjectProperty,
		const TArray<void*>& RawData,
		TArray<TObjectKey<UClass>>& OutBaseClasses,
		TArray<UClass*>& OutAllClasses) const = 0;

	/**
	 * Initialize any asset-type specific property on creation/before it is registered.
	 * It runs before SetFromAsset, so the asset path is still empty here, and the targeted
	 * properties are immutable so Init() is the only legal write.
	 */
	virtual void InitializeNewVerseAsset(const FAssetData& AssetData, verse::asset* NewVerseAsset) const {}

private:
	void OnAssetPicked(const FAssetData& AssetData) const;
	bool TryApplyAsset(const FAssetData& AssetData, const FText& TransactionText) const;
	void SetValueAsNewVerseAsset(const TSharedRef<IPropertyHandle>& InPropertyHandle,
		const UClass* VerseAssetPtrClass, const FAssetData& AssetData) const;

	void OnCopy() const;
	void OnPaste() const;
	bool OnCanPaste() const;
	bool TryResolveClipboardAsset(FAssetData& OutAssetData) const;

	TSharedPtr<IPropertyHandle> PropertyHandle;
	TSharedPtr<IPropertyHandle> AssetPropertyHandle;
	TArray<TObjectKey<UClass>> VerseAssetBaseClasses;
	TMap<FString, TObjectKey<UClass>> AssetPathToVerseClassMap;

	/** Memoized TryResolveClipboardAsset state, invalidated by a clipboard change or by CustomizeHeader running again. */
	mutable FString CachedClipboardText;
	mutable FAssetData CachedClipboardAssetData;
	mutable bool bCachedClipboardCanPaste = false;
	mutable bool bHasCachedClipboardResult = false;
};

namespace VerseAssetCustomizationUtils
{
	/** Expands accepted base classes into themselves plus every subclass, which is the set the picker filters against. */
	void ExpandVerseAssetBaseClasses(const TArray<TObjectKey<UClass>>& BaseClasses, TArray<UClass*>& OutAllClasses);
}
