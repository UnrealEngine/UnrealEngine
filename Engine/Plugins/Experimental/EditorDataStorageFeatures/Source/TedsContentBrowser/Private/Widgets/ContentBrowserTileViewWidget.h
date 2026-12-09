// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Styling/SlateColor.h"
#include "Types/SlateStructs.h"
#include "UObject/ObjectMacros.h"

#include "ContentBrowserTileViewWidget.generated.h"

class IEditorDataStorageProvider;
class UScriptStruct;
struct FSlateBrush;

namespace Purpose
{
	FName GetPurposeNamespace();
	FName GetPurposeName();
}

UCLASS()
class UContentBrowserTileViewWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UContentBrowserTileViewWidgetFactory() override = default;

	TEDSCONTENTBROWSER_API virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	TEDSCONTENTBROWSER_API void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Content Browser Label + Thumbnail widget
USTRUCT()
struct FContentBrowserTileViewWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	TEDSCONTENTBROWSER_API FContentBrowserTileViewWidgetConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	virtual TConstArrayView<const UScriptStruct*> GetAdditionalColumnsList() const override;

	/**
	 * Returns the height of the name area of a tile: two lines of the name font in the view of a content source, else the height of
	 * SAssetTileItem::GetNameAreaMaxDesiredHeight
	 */
	static float GetNameAreaHeight(bool bIsContentSourceView);

private:

	/** Common data needed for various function */
	struct FTedsTileViewCommonArguments
	{
		UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;
		UE::Editor::DataStorage::IUiProvider* DataStorageUi = nullptr;
		UE::Editor::DataStorage::RowHandle TargetRow;
		UE::Editor::DataStorage::RowHandle WidgetRow;
		UE::Editor::DataStorage::RowHandle ParentWidgetRowHandle;
		bool bIsAsset = false;
		/** True if the tile shows the type line of its row. A folder with a type line has the background and the shadow of an asset */
		bool bShowsTypeLine = false;
		TSharedPtr<SWidget> ThumbnailWidget;
		/** The tile, by a weak pointer, because the lambdas of the tile keep a copy of these arguments */
		TWeakPtr<SWidget> TileItem;
	};

	/** Returns the content of the tile of TargetRow, in the asset layout or the folder layout */
	static TSharedRef<SWidget> MakeTileContent(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		bool bIsAsset,
		const TWeakPtr<SWidget>& TileItem);

	/** Returns true if the mouse is over the tile */
	static bool IsTileHovered(const FTedsTileViewCommonArguments& InTedsTileViewCommonArguments);

	/** Returns true if the tile is selected */
	static bool IsTileSelected(const FTedsTileViewCommonArguments& InTedsTileViewCommonArguments);

	/**
	 * Returns true if the widget with the keyboard focus holds the tile, such as the list view, which gives a selected tile the active
	 * selection color, as STableRow. A widget with the focus inside the tile, such as a text box, gives false
	 */
	static bool IsTileListFocused(const FTedsTileViewCommonArguments& InTedsTileViewCommonArguments);

	/** Get the folder shadow image */
	static const FSlateBrush* GetFolderBackgroundShadowImage(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Get the folder image slot border */
	static const FSlateBrush* GetFolderSlotBorder(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Get the asset thumbnail border to use */
	static const FSlateBrush* GetAssetThumbnailBorderOverride(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Get the name are background image */
	static const FSlateBrush* GetNameAreaBackgroundImage(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Get the font to use for the thumbnail label */
	static FSlateFontInfo GetThumbnailFont();

	/** Get the name area text color */
	static FSlateColor GetNameAreaTextColor(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Gets the visibility of the asset class label in thumbnails */
	static EVisibility GetAssetClassLabelVisibility(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Gets the color and opacity of the asset class type */
	static FSlateColor GetAssetClassLabelTextColor(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Gets the background image for folders */
	static const FSlateBrush* GetFolderBackgroundImage(FTedsTileViewCommonArguments InTedsTileViewCommonArguments);

	/** Create the thumbnail widget through TEDS */
	static TSharedPtr<SWidget> CreateThumbnailWidget(FTedsTileViewCommonArguments InTedsTileViewCommonArguments, UE::Editor::DataStorage::RowHandle& OutThumbnailWidgetRowHandle);

	/** Create the item type widget through TEDS */
	static TSharedPtr<SWidget> CreateItemTypeWidget(FTedsTileViewCommonArguments InTedsTileViewCommonArguments, UE::Editor::DataStorage::RowHandle& OutItemTypeWidgetRowHandle);
};
