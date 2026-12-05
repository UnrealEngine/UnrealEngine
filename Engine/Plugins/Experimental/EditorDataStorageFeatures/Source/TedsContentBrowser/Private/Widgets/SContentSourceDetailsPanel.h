// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class FActiveTimerHandle;
class SBox;
class SNavigableContentView;
class SWidget;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IUiProvider;
}

namespace TedsContentBrowser::Private
{
	class FItemDetailsView;

	/**
	 * The details panel of SNavigableContentView, on the right of the table viewer. It shows:
	 * - one selected row, built by the constructor of the details purpose which matches the row, else MakeItemDetailsWidget with the
	 *   name, the path and the column values of the row;
	 * - several selected rows, as their count, their thumbnails, and the value of each column which they share, as the details panel
	 *   of the editor shows several objects;
	 * - with no selection, the current folder, or the rows inside the root when the root has no details constructor
	 */
	class SContentSourceDetailsPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceDetailsPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

		virtual ~SContentSourceDetailsPanel() override;

	private:
		// The tests read the shown rows and the details
		friend class ::FNavigableContentViewSpec;

		// Shows the selected rows of the table viewer of the view, else its current folder
		void UpdateDetails();

		// Builds the shown details again, for rows which stay the same and change their values or the rows inside them
		void RebuildDetails();

		// Returns the details of a row with no details constructor: its name, its path, its asset and its column values
		TSharedRef<SWidget> MakeDefaultDetails(
			const SNavigableContentView& PinnedView,
			UE::Editor::DataStorage::IUiProvider& StorageUi,
			UE::Editor::DataStorage::RowHandle Row) const;

		// Returns the summary of several rows: their count, their thumbnails, and the value of each column which they share
		TSharedRef<SWidget> MakeRowsSummary(
			const SNavigableContentView& PinnedView,
			UE::Editor::DataStorage::IUiProvider& StorageUi,
			TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows,
			bool bAreRowsSelected);

		// Removes the widget rows of the shown widgets
		void RemoveWidgetRows();

		TWeakPtr<SNavigableContentView> View;

		// The data storage of the view, which the destructor reads after the view is gone
		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

		// The details widget of DetailsRows
		TSharedPtr<SBox> DetailsBox;

		// The rows of the details, sorted by their handle
		TArray<UE::Editor::DataStorage::RowHandle> DetailsRows;

		// True if DetailsRows are the selected rows, false if they are the current folder or the rows inside the root
		bool bAreDetailsRowsSelected = false;

		// True while the panel shows the summary of the rows inside the root, also with no row inside it
		bool bIsRootSummary = false;

		// True from RebuildDetails to the next UpdateDetails, which then builds the details of DetailsRows again
		bool bIsRebuildRequested = false;

		// The timer which builds the summary of the root again after a change of the shown rows
		TSharedPtr<FActiveTimerHandle> PendingRootSummaryRebuild;

		// The revision of the shown rows of the view in the summary of the root
		uint32 RootSummaryRevision = 0;

		// The view which the details of DetailsRows give to their next build, in the metadata of the panel
		TSharedPtr<FItemDetailsView> DetailsView;

		// The arguments of the details constructors, which name the content source of the view
		UE::Editor::DataStorage::FMetaData DetailsArguments;

		// The widget row of the widget of a details constructor, which UpdateDetails removes with the widget
		UE::Editor::DataStorage::RowHandle DetailsWidgetRow = UE::Editor::DataStorage::InvalidRowHandle;

		// The widget rows of the thumbnails of the summary of several rows, which UpdateDetails removes with the widgets
		TArray<UE::Editor::DataStorage::RowHandle> ThumbnailWidgetRows;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceDetailsPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
