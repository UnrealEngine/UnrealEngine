// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Widgets/Pickers/TedsPickerDelegates.h"

#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;
class UStruct;
enum class EThumbnailSize : uint8;
struct FVirtualPathColumn_Experimental;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class STedsTableViewer;
} // namespace UE::Editor::DataStorage

namespace UE::Editor::DataStorage::QueryStack
{
	class FQueryNode;
	class FRelationRowNode;
	class FRowFilterNode;
	class IRowNode;
} // namespace UE::Editor::DataStorage::QueryStack

namespace UE::Editor::AssetData
{
	// Lists the assets referenced by Verse type rows with the standard asset widgets and tooltips.
	// Selection reports the Verse type row, not the asset row.
	class SVerseTypePickerContext : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SVerseTypePickerContext)
			: _BaseType(nullptr)
			, _ShowBaseType(true)
			, _AutohideSearchBar(false)
			, _GenerateRowToolTips(true)
			, _ExpandToolTipsByDefault(true)
			{}
			// Lists this type and its subtypes (Verse class hierarchy). Required for any results to show.
			SLATE_ARGUMENT(UStruct*, BaseType)

			// When false, BaseType itself is excluded from the results (only subtypes are listed).
			SLATE_ARGUMENT(bool, ShowBaseType)

			// When true, the search bar is hidden and searching is disabled.
			SLATE_ARGUMENT(bool, AutohideSearchBar)

			// When true, each row builds an SRowToolTip.
			SLATE_ARGUMENT(bool, GenerateRowToolTips)

			// When true, row tooltips open with their extended details shown; when false they open collapsed to the summary until Ctrl+Alt is held.
			SLATE_ARGUMENT(bool, ExpandToolTipsByDefault)

			// Stable identity used to persist the picker options per picker instance.
			// When unset, the options are not persisted and last only for this widget's lifetime
			// (mirrors FAssetPickerConfig::SaveSettingsName).
			SLATE_ARGUMENT(FName, SaveSettingsName)

			// Fired when the selection changes, reporting the selected Verse type row,
			// or InvalidRowHandle when the selection is cleared or the type row can't be resolved.
			SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		SLATE_END_ARGS()

		TEDSASSETDATA_API void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> MakeTableViewer(const TSharedPtr<DataStorage::QueryStack::IRowNode>& InViewerRowsNode);
		TSharedRef<SWidget> MakeToolbar(bool bSearchingEnabled);
		TSharedRef<SWidget> MakeViewOptionsMenu();
		void AddThumbnailSizeSection(FMenuBuilder& MenuBuilder);
		void AddTooltipExpansionSection(FMenuBuilder& MenuBuilder);

		void RestoreThumbnailSize();
		void SetThumbnailSize(EThumbnailSize NewSize);
		bool IsThumbnailSizeChecked(EThumbnailSize Size) const;

		void InitializeTooltipExpansion(bool bExpandToolTips);
		void ToggleExpandToolTips();
		bool AreToolTipsExpanded() const;

		TSharedRef<DataStorage::QueryStack::FRowFilterNode> MakeSearchFilterNode(const TSharedRef<DataStorage::QueryStack::IRowNode>& InRowSource);
		bool MatchesSearchText(const FVirtualPathColumn_Experimental& VirtualPathColumn) const;
		void OnSearchTextChanged(const FText& InSearchText);

		// Translates the selected asset row back to the Verse type row that redirected to it before reporting.
		void OnAssetPickerSelectionChanged(DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

		FOnSelectionChanged OnSelectionChanged;

		// The data storage feature this context was constructed against.
		DataStorage::ICoreProvider* Storage = nullptr;

		// The Verse type query node, cached so it stays alive for this widget.
		TSharedPtr<DataStorage::QueryStack::FQueryNode> QueryNode;

		// Replaces each Verse type row with its asset's Content Browser row by following the VerseTypeAsset relation.
		TSharedPtr<DataStorage::QueryStack::FRelationRowNode> RedirectNode;

		// The relation type followed to find a Verse type row's asset row.
		DataStorage::RelationTypeHandle VerseTypeAssetRelation = DataStorage::InvalidRelationTypeHandle;

		TSharedPtr<DataStorage::QueryStack::FRowFilterNode> SearchFilterNode;
		FText SearchText;

		// None disables persistence.
		FName SaveSettingsName;

		TSharedPtr<DataStorage::STedsTableViewer> TableViewer;
		EThumbnailSize CurrentThumbnailSize{};
		bool bGenerateRowToolTips = true;
	};
} // namespace UE::Editor::AssetData
