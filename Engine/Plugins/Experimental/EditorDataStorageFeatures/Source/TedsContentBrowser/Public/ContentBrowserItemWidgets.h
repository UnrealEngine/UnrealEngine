// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Styling/SlateColor.h"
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
 * The widget purposes of the view of a content source, the parts of the Content Browser look which a widget constructor of a content
 * source uses, and the favorites of a content source. A content source shows its own data with a constructor registered under a purpose
 */
namespace UE::Editor::ContentBrowser
{
	/**
	 * The label of an item: the text of its name on its tile, in the navigation tree and in the Favorites list. A content source
	 * registers a constructor with the conditions of its rows
	 */
	UE_INTERNAL TEDSCONTENTBROWSER_API DataStorage::IUiProvider::FPurposeID GetItemLabelPurpose();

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
	 * The file icon of an item which is not a folder: in the Name cell of the List and the Column views at the small sizes, and in the
	 * Favorites list. A content source registers a constructor with the conditions of its rows, which returns MakeFileIconWidget. A row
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
