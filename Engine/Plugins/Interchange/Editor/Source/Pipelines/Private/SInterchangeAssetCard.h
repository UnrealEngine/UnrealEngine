// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/DelegateCombinations.h"
#include "Internationalization/Text.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableViewBase.h"

class UClass;
struct FInterchangeConflictInfo;

DECLARE_DELEGATE_OneParam(FInterchangeCard_OnImportAssetTypeChanged, bool)
DECLARE_DELEGATE_RetVal(bool, FInterchangeCard_ShouldImportAssetType)

/** The assets of one class that the import will create. */
struct FInterchangeAssetCardClassEntry
{
	UClass* AssetClass = nullptr;
	TArray<FString> AssetDisplayLabels;
};

class SInterchangeAssetCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SInterchangeAssetCard)
		: _IsImportSettingEditable(true)
		{}
		/** The asset classes shown by the card, the first entry gives the card icon. Must not be empty. */
		SLATE_ARGUMENT(TArray<FInterchangeAssetCardClassEntry>, ClassEntries)
		/** Display name of the import setting bound to the card toggle. The card has no toggle when this is empty. */
		SLATE_ARGUMENT(FText, ImportSettingDisplayName)
		SLATE_ARGUMENT(FText, ImportSettingTooltip)
		SLATE_ATTRIBUTE(bool, IsImportSettingEditable)
		SLATE_EVENT(FInterchangeCard_ShouldImportAssetType, ShouldImportAssetType)
		SLATE_EVENT(FInterchangeCard_OnImportAssetTypeChanged, OnImportAssetTypeChanged)
	SLATE_END_ARGS()

public:
	/** Construct this widget */
	void Construct(const FArguments& InArgs);

	bool RefreshHasConflicts(const TArray<FInterchangeConflictInfo>& InConflictInfos);

protected:

	bool HasImportSetting() const;
	FText GetCardLabelText() const;
	FText GetCardTooltipText() const;

	TArray<FInterchangeAssetCardClassEntry> ClassEntries;
	int32 CardAssetCount = 0;
	FText ImportSettingDisplayName;
	bool bHasConflictWarnings = false;

	/** Delegate to invoke when we update the should import asset type UI. */
	FInterchangeCard_ShouldImportAssetType ShouldImportAssetType;

	/** Delegate to invoke when should import asset type value change. */
	FInterchangeCard_OnImportAssetTypeChanged OnImportAssetTypeChanged;
};

class SInterchangeAssetCardList : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SInterchangeAssetCardList)
		: _AssetCards()
		{}
		SLATE_ARGUMENT(TArray<TSharedPtr<SInterchangeAssetCard>>*, AssetCards)
	SLATE_END_ARGS()

public:
	/** Construct this widget */
	void Construct(const FArguments& InArgs);

	void RefreshList();

private:

	TArray<TSharedPtr<SInterchangeAssetCard>>* AssetCards;

	TSharedRef<ITableRow> MakeAssetCardListRowWidget(TSharedPtr<SInterchangeAssetCard> InElement, const TSharedRef<STableViewBase>& OwnerTable);

	TSharedPtr <SListView<TSharedPtr<SInterchangeAssetCard>>> AssetCardList;
};
