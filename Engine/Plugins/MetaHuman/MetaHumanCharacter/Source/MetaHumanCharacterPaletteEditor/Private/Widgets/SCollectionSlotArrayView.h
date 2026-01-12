// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipeline.h"

#include "Framework/SlateDelegates.h"
#include "Widgets/SCompoundWidget.h"

class UMetaHumanCharacterInstance;

class SCollectionSlotArrayView : public SCompoundWidget
{
public:
	typedef typename TSlateDelegates<TSharedPtr<FMetaHumanCharacterPaletteItem>>::FOnSelectionChanged FOnSelectionChanged;
	typedef TDelegate<void(TSharedPtr<FMetaHumanCharacterPaletteItem>, FName)> FOnMouseButtonDoubleClick;
	typedef FSimpleDelegate FOnCollectionModified;

	SLATE_BEGIN_ARGS(SCollectionSlotArrayView) 
		: _ActiveBuildQuality(EMetaHumanCharacterPaletteBuildQuality::Preview)
	{}
		SLATE_ARGUMENT(UMetaHumanCharacterInstance*, MetaHumanInstance)
		/** True if this asset is allowed to edit the Collection, otherwise it will only view the Collection's contents */
		SLATE_ARGUMENT(bool, IsCollectionEditable)
		SLATE_ATTRIBUTE(EMetaHumanCharacterPaletteBuildQuality, ActiveBuildQuality)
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
	FOnSelectionChanged OnSelectionChangedDelegate;
	FOnMouseButtonDoubleClick OnMouseButtonDoubleClickDelegate;
	FOnCollectionModified OnCollectionModifiedDelegate;
	bool bIsCollectionEditable = false;
};

