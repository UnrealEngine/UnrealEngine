// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Internationalization/Text.h"
#include "PropertyHandle.h"

class FAssetThumbnail;
class SBorder;
class SComboButton;
struct FAssetData;
struct FGeometry;

namespace verse
{ 
	class asset;
}

/** Delegate used to set a verse asset */
DECLARE_DELEGATE_OneParam(FOnSetVerseAsset, const verse::asset* /*VerseAsset*/);

/**
 * Simulates an verse asset property field
 */
class SVerseAssetPropertyEntryBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseAssetPropertyEntryBox)
		: _AllowedClass(UVerseAssetPtr::StaticClass())
		, _ThumbnailSize(FIntPoint(48, 48))
		, _ThumbnailPool(nullptr)
		{}
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, PropertyHandle)
		SLATE_ARGUMENT(const UClass*, AllowedClass)
		SLATE_ARGUMENT(FIntPoint, ThumbnailSize)
		SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
		/** Called when the asset value changes */
		SLATE_EVENT(FOnSetVerseAsset, OnAssetChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	~SVerseAssetPropertyEntryBox();

private:

	TSharedRef<SWidget> OnGetMenuContent();
	FAssetData GetAssetData() const;
	verse::asset* GetSelectedAsset() const;
	const FSlateBrush* GetThumbnailBorder() const;
	FText OnGetAssetName() const;
	void OnSetAsset(const verse::asset* Asset);
	bool IsEnabled() const;
	bool ShouldFilterAsset(const FAssetData& AssetData) const;
	FText OnGetToolTip() const;
	void OnAssetSelected(const FAssetData& AssetData);
	bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
	void OnAssetDropped(const FDragDropEvent&, TArrayView<FAssetData> InAssets);
	FReply OnAssetThumbnailDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent);
	void OnOpenAssetEditor();
	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	TSharedPtr<SComboButton> AssetComboButton;
	TSharedPtr<FAssetThumbnail> AssetThumbnail;
	TSharedPtr<SBorder> ThumbnailBorder;

	FOnSetVerseAsset OnAssetChanged;
	TSharedPtr<IPropertyHandle> PropertyHandle;
	TAttribute<const UClass*> AllowedClass;
	TObjectPtr<const UClass> UEAssetClass;
	TMap<const verse::asset*, const UObject*> VerseToUE;
	TMap<FAssetData, const verse::asset*> UEToVerse;
	bool bHandleObjectsReplacedRegistered = false;
};

