// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Widgets/Pickers/TedsPickerDelegates.h"

#include "AssetThumbnail.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;
struct FVirtualPathColumn_Experimental;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class STedsTableViewer;

	namespace QueryStack
	{
		class FRowFilterNode;
		class IRowNode;
	}
} // namespace UE::Editor::DataStorage

namespace UE::Editor::AssetData
{
	// The shared view embedded by the picker contexts, not a standalone picker widget.
	// A hosting context supplies the rows through RowSource, and must produce rows carrying the Content Browser asset columns.
	class STedsAssetPickerView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsAssetPickerView)
			: _AutohideSearchBar(false)
			, _GenerateRowToolTips(true)
			, _ExpandToolTipsByDefault(true)
			{}
			// Query stack node supplying the Content Browser asset rows to list. Required.
			SLATE_ARGUMENT(TSharedPtr<DataStorage::QueryStack::IRowNode>, RowSource)

			// When true, the search bar is hidden and searching is disabled.
			SLATE_ARGUMENT(bool, AutohideSearchBar)

			// When true, each row builds an SRowToolTip.
			SLATE_ARGUMENT(bool, GenerateRowToolTips)

			// Initial expansion state for row tooltips: expanded with their extended details shown, or collapsed to the summary
			// until Ctrl+Alt is held. Overridden by the persisted state when SaveSettingsName is set.
			SLATE_ARGUMENT(bool, ExpandToolTipsByDefault)

			// Stable identity used to persist the picker options per picker instance.
			// When unset, the options are not persisted and last only for this widget's lifetime (mirrors FAssetPickerConfig::SaveSettingsName).
			SLATE_ARGUMENT(FName, SaveSettingsName)

			// Fired when the selection changes, reporting the selected asset row.
			SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)

			// Appends context-specific entries after the common entries in the View Options gear menu.
			SLATE_EVENT(FOnExtendViewOptionsMenu, OnExtendViewOptionsMenu)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		//~ Widget construction
		// Builds the table viewer listing the asset rows supplied by InViewerRowsNode.
		TSharedRef<SWidget> MakeTableViewer(const TSharedPtr<DataStorage::QueryStack::IRowNode>& InViewerRowsNode);

		// Builds the toolbar row: the search bar (when searching is enabled) next to the View Options gear.
		TSharedRef<SWidget> MakeToolbar(bool bSearchingEnabled);

		//~ View Options menu
		// Builds the View Options gear menu content: the common entries (thumbnail size, tooltip expansion), then the context extension.
		TSharedRef<SWidget> MakeViewOptionsMenu();

		// Lets the hosting context append its entries after the common View Options entries.
		void ExtendViewOptionsMenu(FMenuBuilder& MenuBuilder);

		// Appends the thumbnail-size radio section to the View Options menu.
		void AddThumbnailSizeSection(FMenuBuilder& MenuBuilder);

		// Appends the Always Expand Tooltips toggle to the View Options menu; skipped when row tooltips are disabled.
		void AddTooltipExpansionSection(FMenuBuilder& MenuBuilder);

		//~ Thumbnail size
		// Reads the persisted thumbnail size, when there is one, and writes the initial thumbnail columns onto the table-viewer widget row.
		void RestoreThumbnailSize();

		// Persists the new size (when a SaveSettingsName was supplied) and mutates the thumbnail columns on the table-viewer widget row in place.
		void SetThumbnailSize(EThumbnailSize NewSize);
		bool IsThumbnailSizeChecked(EThumbnailSize Size) const;

		//~ Tooltip expansion
		// Writes the initial row tooltip expansion state, preferring the persisted state over bExpandToolTips when SaveSettingsName is set.
		void InitializeTooltipExpansion(bool bExpandToolTips);

		// Flips the expansion column on the table-viewer widget row in place and persists the new state.
		void ToggleExpandToolTips();

		// True unless the table-viewer widget row carries FCollapsedRowToolTipsTag; an unavailable row reads as expanded.
		bool AreToolTipsExpanded() const;

		//~ Search
		// Builds the search filter node stacked on InRowSource, filtering the asset rows by MatchesSearchText.
		TSharedRef<DataStorage::QueryStack::FRowFilterNode> MakeSearchFilterNode(const TSharedRef<DataStorage::QueryStack::IRowNode>& InRowSource);

		// True when the row's Content Browser virtual path contains every whitespace-separated token of the current search text.
		bool MatchesSearchText(const FVirtualPathColumn_Experimental& VirtualPathColumn) const;

		// Reruns the search filter with the new text.
		void OnSearchTextChanged(const FText& InSearchText);

		//~ Selection
		// Forwards the table viewer selection to the owner's delegate.
		void OnTableViewerSelectionChanged(DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

		FOnSelectionChanged OnSelectionChanged;
		FOnExtendViewOptionsMenu OnExtendViewOptionsMenu;

		// Search over the asset rows' Content Browser virtual path, stacked on top of RowSource.
		TSharedPtr<DataStorage::QueryStack::FRowFilterNode> SearchFilterNode;

		// Current search text, read by SearchFilterNode's filter.
		FText SearchText;

		// Data storage, cached in Construct; non-null whenever the widget constructed successfully, which every other method relies on.
		DataStorage::ICoreProvider* Storage = nullptr;

		// Persistence key for this picker's view options; None disables persistence.
		FName SaveSettingsName;

		// The table viewer listing the asset rows.
		TSharedPtr<DataStorage::STedsTableViewer> TableViewer;

		// Current thumbnail size, mirrored into the thumbnail columns on the table-viewer widget row.
		EThumbnailSize CurrentThumbnailSize = EThumbnailSize::Medium;

		// Whether rows build tooltips, mirrored from the construction args; gates the tooltip View Options entries.
		bool bGenerateRowToolTips = true;
	};
} // namespace UE::Editor::AssetData
