// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "AssetThumbnail.h"
#include "AssetRegistry/AssetData.h"
#include "UObject/SoftObjectPath.h"

#define UE_API USERASSETTAGSEDITOR_API

// Defined privately: nothing outside this module constructs a player, it only passes one along.
namespace UE::TaggedAssetBrowser { class FAssetPreviewMoviePlayer; }

/**
 * Configures the details thumbnail slot for a given asset. The implementer owns the slot entirely -- it sets the
 * content (SVerticalBox::FSlot::AttachWidget) and any sizing/alignment/padding it wants -- so the caller controls
 * the footprint rather than being boxed into a fixed size.
 */
DECLARE_DELEGATE_TwoParams(FOnConfigureThumbnailSlot, SVerticalBox::FSlot&, const FAssetData&);

/** Resolves the movie an asset previews in place of its thumbnail. Return a null path for assets without one. */
DECLARE_DELEGATE_RetVal_OneParam(FSoftObjectPath, FOnGetPreviewMoviePath, const FAssetData&);

namespace UE::TaggedAssetBrowser
{
	/** The asset registry tag an asset exposes to advertise a preview movie. */
	static const FName PreviewMoviePathTagName("PreviewMoviePath");

	/**
	 * Reads a preview movie path out of an asset's registry tags. An asset opts in by declaring an
	 * AssetRegistrySearchable FSoftObjectPath property named after the tag, pointing at a media source.
	 * Returns a null path when the tag is missing or empty.
	 */
	USERASSETTAGSEDITOR_API FSoftObjectPath GetPreviewMoviePathFromAssetTag(const FAssetData& AssetData, FName TagName = PreviewMoviePathTagName);
}

struct FDisplayedPropertyData
{
	DECLARE_DELEGATE_RetVal_OneParam(bool, FShouldDisplayProperty, const FAssetData&)
	DECLARE_DELEGATE_RetVal_OneParam(TSharedRef<SWidget>, FGenerateWidget, const FAssetData&)

	FShouldDisplayProperty ShouldDisplayPropertyDelegate;
	FGenerateWidget NameWidgetDelegate;
	FGenerateWidget ValueWidgetDelegate;
};

struct FAssetDetailsDisplayInfo
{
	DECLARE_DELEGATE_RetVal_OneParam(FText, FGetDescription, const FAssetData&);
	DECLARE_DELEGATE_RetVal_OneParam(TSharedRef<SWidget>, FGetCustomWidget, const FAssetData&);

	FGetDescription GetDescriptionDelegate;
	TArray<FDisplayedPropertyData> DisplayedProperties;

	/** If bound, generates an arbitrary widget shown below the property list (e.g. an interactive preview). */
	FGetCustomWidget GetCustomWidgetDelegate;
};

struct FTaggedAssetBrowserDetailsDisplayDatabase
{
	USERASSETTAGSEDITOR_API static void RegisterClass(UClass* Class, FAssetDetailsDisplayInfo ClassInfo);
	static TMap<UClass*, FAssetDetailsDisplayInfo> Data;
};

DECLARE_DELEGATE_OneParam(FOnAssetTagActivated, const FName& UserAssetTag);

class SUserAssetTag : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SUserAssetTag)
	{
	}
		SLATE_EVENT(FOnAssetTagActivated, OnAssetTagActivated)
		SLATE_ARGUMENT(TOptional<FText>, OnAssetTagActivatedTooltip)
	SLATE_END_ARGS()

	// TODO (ME) Add Domain Info for global lookup for additional info such as tooltip, description etc
	UE_API void Construct(const FArguments& InArgs, const FName& UserAssetTag);

private:
	UE_API FReply OnClicked() const;

private:
	FName UserAssetTag;
	FOnAssetTagActivated OnAssetTagActivated;
	TOptional<FText> OnAssetTagActivatedTooltip;
};

class SUserAssetTagRow : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SUserAssetTagRow)
		{
		}
		SLATE_EVENT(FOnAssetTagActivated, OnAssetTagActivated)
		SLATE_ARGUMENT(TOptional<FText>, OnAssetTagActivatedTooltip)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, const FAssetData& Asset);
};

/**
 * The default widget for the right hand side of the tagged asset browser, showing details of the selected assets.
 * It requires previous configuration using the FUserAssetTag
 */
class SUserAssetTagBrowserSelectedAssetDetails : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal_OneParam(TSharedRef<SWidget>, FOnGenerateWidget, const FAssetData& AssetData)
	
	SLATE_BEGIN_ARGS(SUserAssetTagBrowserSelectedAssetDetails)
		: _ShowThumbnailSlotWidget(EVisibility::Visible)
		, _MaxDesiredDescriptionWidth(300.f)
		, _MaxDesiredPropertiesWidth(300.f)
		{
		}
		SLATE_ATTRIBUTE(EVisibility, ShowThumbnailSlotWidget)
		SLATE_EVENT(FOnConfigureThumbnailSlot, OnConfigureThumbnailSlot)
		SLATE_EVENT(FOnAssetTagActivated, OnAssetTagActivated)
		SLATE_ARGUMENT(TOptional<FText>, OnAssetTagActivatedTooltip)

		/**
		 * The player used to preview movies. Without one the thumbnail is always shown. Held weakly: the owner that
		 * supplies it keeps a single player alive across selections, and this widget only borrows it.
		 */
		SLATE_ARGUMENT(TWeakPtr<UE::TaggedAssetBrowser::FAssetPreviewMoviePlayer>, PreviewMoviePlayer)

		/** Resolves the preview movie for the asset. Defaults to reading the asset's preview movie registry tag. */
		SLATE_EVENT(FOnGetPreviewMoviePath, OnGetPreviewMoviePath)
	
		/* Text will automatically wrap according to actual width.
		 * With this you can specify the maximum width you want the description to be; this is not the actual width.
		 * Actual width might be increased due to big asset names.
		 */
		SLATE_ARGUMENT(float, MaxDesiredDescriptionWidth)
		SLATE_ARGUMENT(float, MaxDesiredPropertiesWidth)

	SLATE_END_ARGS()
	
	/** Constructs this widget with InArgs */
	UE_API void Construct(const FArguments& InArgs, const FAssetData& Asset);

private:
	UE_API FReply CopyAssetPathToClipboard() const;
	
private:
	FAssetData AssetData;
	TAttribute<EVisibility> ShowThumbnailSlot;
	FOnConfigureThumbnailSlot OnConfigureThumbnailSlotDelegate;
	TSharedPtr<FAssetThumbnail> CurrentAssetThumbnail;
	FOnAssetTagActivated OnAssetTagActivated;
	TOptional<FText> OnAssetTagActivatedTooltip;
	TWeakPtr<UE::TaggedAssetBrowser::FAssetPreviewMoviePlayer> PreviewMoviePlayer;
	FOnGetPreviewMoviePath OnGetPreviewMoviePathDelegate;

	/** Optional detail sections built once in Construct; their slot visibility follows whether these are valid. */
	TSharedPtr<SWidget> DescriptionWidget;
	TSharedPtr<SWidget> OptionalPropertiesWidget;
	TSharedPtr<SWidget> CustomWidget;

	// Declared in top-to-bottom display order. The optional sections return null when there is nothing to show,
	// and their slot visibility is driven by the cached widget below.
	UE_API TSharedRef<SWidget> CreateAssetThumbnailWidget();
	/** The preview movie takes the thumbnail's place; returns null when the asset has no movie to fall back to it. */
	UE_API TSharedPtr<SWidget> CreatePreviewMovieWidget();
	UE_API TSharedRef<SWidget> CreateTitleWidget();
	UE_API TSharedRef<SWidget> CreateTypeWidget();
	UE_API TSharedPtr<SWidget> CreateDescriptionWidget();
	UE_API EVisibility GetDescriptionVisibility() const;
	UE_API TSharedPtr<SWidget> CreateOptionalPropertiesList();
	UE_API EVisibility GetOptionalPropertiesVisibility() const;
	UE_API TSharedPtr<SWidget> CreateCustomWidget();
	UE_API EVisibility GetCustomWidgetVisibility() const;
	UE_API TSharedRef<SWidget> CreatePathWidget();
	UE_API TSharedRef<SWidget> CreateAssetTagRow();
};

#undef UE_API
