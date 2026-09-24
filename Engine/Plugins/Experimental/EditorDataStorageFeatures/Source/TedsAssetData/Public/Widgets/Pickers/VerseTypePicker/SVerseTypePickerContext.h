// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Queries/Description.h"
#include "Widgets/Pickers/TedsPickerDelegates.h"

#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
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
	// Uses standard asset widgets for Verse type selections or explicitly supplied asset-value rows.
	class SVerseTypePickerContext : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SVerseTypePickerContext)
			: _BaseType(nullptr)
			, _ShowBaseType(true)
			, _SelectAssetValues(false)
			, _AutohideSearchBar(false)
			, _GenerateRowToolTips(true)
			, _ExpandToolTipsByDefault(true)
			{}
			// Lists this type and its subtypes (Verse class hierarchy). Required for any results to show.
			SLATE_ARGUMENT(UStruct*, BaseType)

			// When false, BaseType itself is excluded from the results (only subtypes are listed).
			SLATE_ARGUMENT(bool, ShowBaseType)

			// When true, QueryStack must supply filtered asset rows and selection reports an asset row.
			SLATE_ARGUMENT(bool, SelectAssetValues)

			// Optional query whose results intersect with the Verse types in the BaseType hierarchy.
			SLATE_ARGUMENT(TOptional<DataStorage::FQueryDescription>, Query)

			// Type rows intersect the hierarchy; asset-value mode requires an already filtered asset row source.
			// Takes precedence over Query.
			SLATE_ARGUMENT(TSharedPtr<DataStorage::QueryStack::IRowNode>, QueryStack)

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

			// Asked once per redirected Content Browser asset row: return true to filter the row out of the picker, false to list it.
			SLATE_EVENT(FOnShouldFilterRow, OnShouldFilterAsset)

			// Reports a Verse type row by default, or an asset row in asset-value mode.
			// InvalidRowHandle represents a cleared or unresolved selection.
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

		// Converts the selected asset row to the context's selection identity.
		void OnAssetPickerSelectionChanged(DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

		FOnSelectionChanged OnSelectionChanged;

		// The data storage feature this context was constructed against.
		DataStorage::ICoreProvider* Storage = nullptr;

		// The Verse type query node, cached so it stays alive for this widget.
		TSharedPtr<DataStorage::QueryStack::FQueryNode> QueryNode;

		// Follows Asset-tagged edges to the Content Browser rows.
		TSharedPtr<DataStorage::QueryStack::FRelationRowNode> RedirectNode;
		TSharedPtr<DataStorage::QueryStack::IRowNode> SelectableTypeRows;

		DataStorage::RelationTypeHandle TypeInheritsFromRelation = DataStorage::InvalidRelationTypeHandle;
		DataStorage::RelationTypeHandle VerseTypeAssetRelation = DataStorage::InvalidRelationTypeHandle;

		TSharedPtr<DataStorage::QueryStack::FRowFilterNode> SearchFilterNode;
		FText SearchText;

		// None disables persistence.
		FName SaveSettingsName;

		TSharedPtr<DataStorage::STedsTableViewer> TableViewer;
		EThumbnailSize CurrentThumbnailSize{};
		bool bGenerateRowToolTips = true;
		bool bSelectAssetValues = false;
	};
} // namespace UE::Editor::AssetData
