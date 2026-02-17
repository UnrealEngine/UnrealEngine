// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipeline.h"

#include "Framework/SlateDelegates.h"
#include "Widgets/SCompoundWidget.h"

class UMetaHumanCharacterInstance;
class UMetaHumanCollection;

class SCollectionSlotArrayView : public SCompoundWidget
{
public:
	typedef typename TSlateDelegates<TSharedPtr<FMetaHumanCharacterPaletteItem>>::FOnSelectionChanged FOnSelectionChanged;
	typedef TDelegate<void(TSharedPtr<FMetaHumanCharacterPaletteItem>, FName)> FOnMouseButtonDoubleClick;
	typedef FSimpleDelegate FOnCollectionModified;

	SLATE_BEGIN_ARGS(SCollectionSlotArrayView) 
	{}
		SLATE_ARGUMENT(UMetaHumanCharacterInstance*, MetaHumanInstance)
		/** 
		 * This widget supports editing a Collection that is different from the MetaHumanInstance's
		 * Collection.
		 * 
		 * If this argument is null, the MetaHumanInstance's Collection will be used.
		 */
		SLATE_ARGUMENT_DEFAULT(UMetaHumanCollection*, MetaHumanCollection) = nullptr;
		/** True if this asset is allowed to edit the Collection, otherwise it will only view the Collection's contents */
		SLATE_ARGUMENT_DEFAULT(bool, IsCollectionEditable) = false;
		SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		SLATE_EVENT(FOnMouseButtonDoubleClick, OnMouseButtonDoubleClick)
		SLATE_EVENT(FOnCollectionModified, OnCollectionModified)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

	virtual bool SupportsKeyboardFocus() const override { return false; }

	/** Write the edited item back to the Collection asset */
	void WriteItemToCollection(const FMetaHumanPaletteItemKey& OriginalItemKey, const TSharedRef<FMetaHumanCharacterPaletteItem>& ModifiedItem);

private:
	void OnSlotDoubleClick(TSharedPtr<FMetaHumanCharacterPaletteItem> Item, FName SlotName);

	TStrongObjectPtr<UMetaHumanCharacterInstance> MetaHumanInstance;
	TStrongObjectPtr<UMetaHumanCollection> MetaHumanCollection;
	FOnSelectionChanged OnSelectionChangedDelegate;
	FOnMouseButtonDoubleClick OnMouseButtonDoubleClickDelegate;
	FOnCollectionModified OnCollectionModifiedDelegate;
	bool bIsCollectionEditable = false;
};

