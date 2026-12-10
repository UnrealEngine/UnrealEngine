// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Styling/SlateColor.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#include "ContentBrowserItemWidgets.generated.h"

class STextBlock;
class SWidget;

/** The values of one row which FNavigableRowsFirstSorter reads before it sorts, so the comparisons read no column */
USTRUCT(MinimalAPI)
struct UE_INTERNAL FContentBrowserSortScratch
{
	GENERATED_BODY()

	/** True if the row is a navigable row (a folder) of the view */
	bool bIsNavigable = false;

	/** The text the row sorts by, or empty for a row without a text */
	FString Text;
};

/**
 * Added by a thumbnail constructor to its widget row. While IsGeneric returns true, the thumbnail shows an icon rather than a rendered
 * image, so a Tiny tile shows the name on it, as on a tiny folder
 */
USTRUCT(MinimalAPI)
struct UE_INTERNAL FItemGenericThumbnailColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TFunction<bool()> IsGeneric;
};

/**
 * The widget purposes of the view of a content source, the parts of the Content Browser look which a widget constructor of a content
 * source uses, and the favorites of a content source. A content source shows its own data with a constructor registered under a purpose
 */
namespace UE::Editor::ContentBrowser
{
	/**
	 * The label of an item: the text of its name on its tile, in the navigation tree and in the details panel.
	 * A content source registers a constructor with the conditions of its rows
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API DataStorage::IUiProvider::FPurposeID GetItemLabelPurpose();

	/**
	 * The details panel of the selected item, on the right of the view. A content source registers a constructor with the conditions
	 * of its rows, which returns MakeItemDetailsWidget. A row with no constructor shows its name, its path and its column values
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API DataStorage::IUiProvider::FPurposeID GetItemDetailsPurpose();

	/**
	 * Returns the key under which the view saves an item, such as a favorite or a selection of its history: each name of the folders from the
	 * root after a '/', then the name of the item, such as "/Verse.org/Colors/Red" for { "Verse.org", "Colors" } and "Red". An
	 * empty ItemName gives the key of the last folder, with a '/' at the end, such as "/Verse.org/Colors/"
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API FString MakeItemPathKey(TConstArrayView<FString> FolderNames, FStringView ItemName);

	/**
	 * Moves each favorite of the content source named ContentSourceName at OldPathKey, or below it, to the same place below NewPathKey,
	 * for an item or a folder which a rename gives a new row. Both keys come from MakeItemPathKey, and name the same kind of row.
	 * The keys compare with their case, as two names of a content source can differ by case only, so give each name in the case which
	 * the view shows. A moved favorite keeps its place in the order of the user. The view finds a rename which keeps the row by itself
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API void RenameFavorites(
		DataStorage::ICoreProvider& Storage,
		FName ContentSourceName,
		FStringView OldPathKey,
		FStringView NewPathKey);

	/**
	 * The file icon of an item which is not a folder: in the Name cell of the List and the Column views at the small sizes. A content
	 * source registers a constructor with the conditions of its rows, which returns MakeFileIconWidget. A row
	 * with no constructor shows the file icon in the foreground color
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API DataStorage::IUiProvider::FPurposeID GetItemFileIconPurpose();

	/** Returns the file icon of SAssetListItem in Color */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<SWidget> MakeFileIconWidget(TAttribute<FSlateColor> Color);

	/**
	 * Returns a text block with Text, in the look which the columns of the widget row give, as the type line of a tile reads them: the
	 * font, the color, the visibility and the overflow policy. With the multiline ellipsis overflow policy, the text wraps, also inside a word
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<STextBlock> MakeItemTextWidget(
		DataStorage::ICoreProvider* Storage,
		DataStorage::RowHandle WidgetRow,
		TAttribute<FText> Text);

	/**
	 * Returns the text block of MakeItemTextWidget with Label, which highlights the search text of the table viewer of the widget row,
	 * as a label constructor shows a label
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<STextBlock> MakeItemLabelWidget(
		DataStorage::ICoreProvider* Storage,
		DataStorage::RowHandle WidgetRow,
		TAttribute<FText> Label);

	/**
	 * Returns the cell of a name column of the List and the Column views, as SAssetListItem: the thumbnail of the row, or its folder or
	 * file icon at the small sizes and for a row with no thumbnail constructor, then Name, which highlights the search text. The file
	 * icon comes from the constructor of GetItemFileIconPurpose
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<SWidget> MakeNameCellWidget(
		DataStorage::ICoreProvider* Storage,
		DataStorage::IUiProvider* StorageUi,
		DataStorage::RowHandle TargetRow,
		DataStorage::RowHandle WidgetRow,
		TAttribute<bool> IsNavigable,
		TAttribute<FText> Name);

	/** Returns the cell of a text column of the List and the Column views, other than the name column */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<SWidget> MakeTextCellWidget(TAttribute<FText> Text);

	/** One line of the details of an item: a key on the left and its value on the right */
	struct UE_INTERNAL FItemDetailsProperty
	{
		/** The name of the line in the saved layout of the details, such as "DiskSize" */
		FName Id;

		FText Label;

		/** The value, read again each time the line paints. The line is hidden while the value is empty */
		TAttribute<FText> Value;

		/** True if the line shows until the user hides it */
		bool bShownByDefault = true;
	};

	/** The data of the details of one item, which MakeItemDetailsWidget lays out */
	struct UE_INTERNAL FItemDetails
	{
		TAttribute<FText> Name;

		/** The lines below the name in the subdued color, such as the path of the item */
		TArray<TAttribute<FText>> Subtitles;

		/** The asset of the item, for the preview area and the buttons. An invalid asset data for an item with no asset */
		FAssetData Asset;

		/** The widget of the preview area for an item with no asset, such as its icon */
		TSharedPtr<SWidget> Preview;

		/**
		 * The type of the item, such as "material". The shown lines and their order are saved for each type of each content source,
		 * and two types which differ only in case share them
		 */
		FName LayoutType;

		TArray<FItemDetailsProperty> Properties;

		/**
		 * Opens the item (its asset in the asset editor, or what a double click on the item opens). The Open button shows while it is
		 * bound and Asset is valid, with the other buttons of the asset
		 */
		FSimpleDelegate OnOpen;
	};

	/**
	 * Returns the details of an item, as the details panel shows them:
	 * - a preview area: the asset in the preview world of the details panel, which the mouse orbits and zooms, once the asset is loaded
	 *   and is a material or an asset which the editor places in a level, else the thumbnail of the asset, with a button which loads
	 *   such an asset, else Preview;
	 * - the name and the subtitles;
	 * - the lines of Properties, which the context menu shows and hides and the mouse drags into a new order;
	 * - the buttons Open and Reference Viewer of the asset, for an item with an asset.
	 * Arguments are the arguments of the details constructor, which name the content source, so each content source keeps its own
	 * lines
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API TSharedRef<SWidget> MakeItemDetailsWidget(
		FItemDetails Details,
		const DataStorage::FMetaDataView& Arguments);

	/**
	 * Sorts the folders before the other rows, the folders by their name and the other rows by their text, as SAssetView sorts the
	 * folders by name and the assets by the sorted column. A descending sort reverses the whole order, so the folders go last, unlike
	 * SAssetView, which keeps them first. The sorter of a column derives from it, and fills the scratch of each row in OnCacheScratch
	 * from the data of the row. The sort runs on worker threads, so OnCacheScratch reads only the TEDS columns and relations
	 */
	class UE_INTERNAL FNavigableRowsFirstSorter
		: public DataStorage::TCachingColumnSorterInterface<DataStorage::FColumnSorterInterface::ESortType::ComparativeSort, FContentBrowserSortScratch>
	{
	public:
		/**
		 * InIdentifier is the name of the column type, so the sorts of the columns keep their own timings. InShortName is the name of the
		 * sort in the tooltip of a header
		 */
		TEDSCONTENTBROWSER_API FNavigableRowsFirstSorter(FName InIdentifier, FText InShortName);

		TEDSCONTENTBROWSER_API virtual FText GetShortName() const override;

		TEDSCONTENTBROWSER_API virtual FName GetIdentifier() const override;

	protected:
		TEDSCONTENTBROWSER_API virtual int32 OnCompare(
			const DataStorage::ICoreProvider& Storage,
			DataStorage::RowHandle Left,
			const FContentBrowserSortScratch& LeftScratch,
			DataStorage::RowHandle Right,
			const FContentBrowserSortScratch& RightScratch) const override final;

	private:
		FName Identifier;

		FText ShortName;
	};
}
