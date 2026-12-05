// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigableContentView.h"

#include "QueryStack/ChangedRowsNode.h"
#include "QueryStack/RowSearchNode.h"
#include "ContentBrowserTileViewWidget.h"
#include "ContentSourceSearch.h"
#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "NavigableContentViewPanels.h"
#include "NavigableContentViewSettings.h"
#include "NavigationTreeRowWidget.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsContentBrowserModule.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowOrderInversionNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowSortNode.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Reverse.h"
#include "Algo/StableSort.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Settings/ContentBrowserSettings.h"
#include "Columns/SlateDelegateColumns.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementSearcher.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformTime.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Templates/UnrealTemplate.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/STedsTileViewer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"

#define LOCTEXT_NAMESPACE "NavigableContentView"

namespace TedsContentBrowser::Private
{
	using namespace UE::Editor::DataStorage;

	// The split used by SContentBrowser between its path tree and its asset view
	constexpr float NavigationTreeSlotSize = 0.2f;
	constexpr float TableViewerSlotSize = 0.8f;

	// Returns true for a view type which the view shows: Tile, List or Column
	static bool IsShownViewType(EAssetViewType::Type ViewType)
	{
		return ViewType == EAssetViewType::Tile || ViewType == EAssetViewType::List || ViewType == EAssetViewType::Column;
	}

	// The most rows BuildPathFromRoot walks up, far deeper than a real folder tree. A corrupt hierarchy can hold a cycle, and TEDS
	// limits its own walks of a hierarchy for the same reason
	constexpr int32 MaxPathDepth = 1024;

	// The key of FAssetTextFilter for the path
	const FName PathSearchKey(TEXT("Path"));

	// The longest time a new search keeps the rows of the last one, before it shows its partial rows
	constexpr double MaxHeldRowsSeconds = 0.5;

	// The largest edge length of a Huge thumbnail in the Grid view, the MaxThumbnailSize of SAssetView for Huge
	constexpr float HugeTileMaxThumbnailSize = 160.f;

	// The search text which each view kept at its destruction, by SettingsName. It is not saved to disk
	TMap<FName, FString> KeptSearchTexts;

	// Returns the header row of a table viewer of the List or the Column view, which the table viewer does not expose
	TSharedPtr<SHeaderRow> FindHeaderRow(const TSharedRef<SWidget>& Widget)
	{
		static const FName HeaderRowType(TEXT("SHeaderRow"));
		if (Widget->GetType() == HeaderRowType)
		{
			return StaticCastSharedRef<SHeaderRow>(Widget);
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(Children->GetChildAt(Index)))
			{
				return HeaderRow;
			}
		}
		return nullptr;
	}

	/**
	 * Passes on the rows of the last query stack until its parent is done searching and sorting, so a change of the search
	 * doesn't show the partial and unsorted rows of each frame of the new search
	 */
	class FHeldRowsNode final : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		FHeldRowsNode(TSharedPtr<IRowNode> InParent, UE::Editor::DataStorage::FRowHandleArrayView HeldRows, TFunction<bool()> InIsParentBusy)
			: Rows(HeldRows)
			, Parent(MoveTemp(InParent))
			, IsParentBusy(MoveTemp(InIsParentBusy))
			, HoldEndSeconds(FPlatformTime::Seconds() + MaxHeldRowsSeconds)
			, Revision(UninitializedRevisionId + 1)
		{
		}

		// IRowNode
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}

		virtual void VisitParents(ParentListCallback Callback) override
		{
			Callback(Parent);
		}

		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override
		{
			return Rows.GetRows();
		}

		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override
		{
			return Rows;
		}
		// ~IRowNode

	protected:
		// IRowNode
		virtual void Update(FTimespan AllottedTime) override
		{
			if (bIsHolding)
			{
				const bool bIsParentReady = Parent->GetRevision() != UninitializedRevisionId && !IsParentBusy();
				if (!bIsParentReady && FPlatformTime::Seconds() < HoldEndSeconds)
				{
					return;
				}
				bIsHolding = false;
			}
			if (Parent->GetRevision() != ParentRevision)
			{
				ParentRevision = Parent->GetRevision();
				Rows = UE::Editor::DataStorage::FRowHandleArray(Parent->GetRows());
				++Revision;
			}
		}
		// ~IRowNode

	private:
		UE::Editor::DataStorage::FRowHandleArray Rows;
		TSharedPtr<IRowNode> Parent;
		TFunction<bool()> IsParentBusy;
		double HoldEndSeconds = 0.0;
		bool bIsHolding = true;
		RevisionId ParentRevision = UninitializedRevisionId;
		RevisionId Revision = UninitializedRevisionId;
	};
}

void SNavigableContentView::Construct(const FArguments& Arguments)
{
	using namespace UE::Editor::DataStorage;
	Storage = Arguments._Storage;
	ContentSource = Arguments._ContentSource;
	checkf(Storage, TEXT("SNavigableContentView reads every row through the data storage, so Storage must be set."));
	checkf(ContentSource, TEXT("SNavigableContentView opens the items through the content source, so ContentSource must be set."));
	QueryDescription = Arguments._QueryDescription;
	if (QueryDescription.Conditions.IsSet() && !QueryDescription.Conditions->IsCompiled())
	{
		QueryDescription.Conditions->Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));
	}
	ExcludedItems = Arguments._ExcludedItems;
	Hierarchy = Arguments._Hierarchy;
	// Only the Tile, List and Column views have a table viewer, so another type, such as Custom, opens the Column view
	ViewType = TedsContentBrowser::Private::IsShownViewType(Arguments._InitialViewType) ? Arguments._InitialViewType : EAssetViewType::Column;
	bShowViewSettings = Arguments._ShowViewSettings;
	SettingsName = Arguments._SettingsName;
	Columns = Arguments._Columns;
	CellWidgetPurpose = Arguments._CellWidgetPurpose;
	TileWidgetPurpose = Arguments._TileWidgetPurpose;
	NameColumn = Arguments._NameColumn.IsValid() || Columns.IsEmpty() ? Arguments._NameColumn : Columns[0].Type;
	TArray<FName> ListHiddenColumnNames;
	TArray<FName> ColumnHiddenColumnNames;
	for (const UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams& Column : Columns)
	{
		// The saved name of a table viewer column, from FTedsTableViewerColumn::GetSavedName, which matches one column type
		const FName ColumnName = Column.Type.IsValid() ? FName(Column.Type->GetPathName()) : NAME_None;
		if (Column.bHiddenInListView)
		{
			ListHiddenColumnNames.Add(ColumnName);
		}
		if (Column.bHiddenInColumnView)
		{
			ColumnHiddenColumnNames.Add(ColumnName);
		}
	}
	HiddenColumnNames = {
		{ EAssetViewType::List, MoveTemp(ListHiddenColumnNames) },
		{ EAssetViewType::Column, MoveTemp(ColumnHiddenColumnNames) } };
	FindColumnSearchersAndNameSorter();
	// Without a name, the breadcrumbs are empty and a word of the search matches no row
	ensureMsgf(!Hierarchy.IsSet() || !NameSearchers.IsEmpty(), TEXT("SNavigableContentView reads the name of each row through the searchers of NameColumn, so a view with a hierarchy needs a name column, the first of Columns or NameColumn, with a cell constructor which gives a searcher."));
	TSet<FName> ColumnKeys;
	ColumnTypesBySearchKey.GetKeys(ColumnKeys);
	// The text search tests the name of the row for the Name key, whatever the name of the name column
	ColumnKeys.Add(FName(TEXT("Name")));
	// The path of the view, for a content source with no Path column, as the Path key of SAssetView
	if (Hierarchy.IsSet())
	{
		ColumnKeys.Add(TedsContentBrowser::Private::PathSearchKey);
	}
	Search = MakeShared<TedsContentBrowser::Private::FContentSourceSearch>(ContentSource.ToSharedRef(), MoveTemp(ColumnKeys), *Storage);
	// Before OnSearchBadgesChanged has a handler, so the saved badges do not save the settings again
	LoadSettings();
	Search->OnSearchTextChanged.AddSPLambda(this, [this]()
	{
		UpdateHighlightText();
		UpdateShownRowsKeepingSelection(/*bHoldsLastRows=*/ true);
	});
	Search->OnSearchBadgesChanged.AddSPLambda(this, [this]()
	{
		SaveSettings();
		UpdateShownRowsKeepingSelection(/*bHoldsLastRows=*/ true);
	});
	UContentBrowserSettings::OnSettingChanged().AddSP(this, &SNavigableContentView::OnContentBrowserSettingChanged);
	ContentSource->OnItemsChanged().AddSP(this, &SNavigableContentView::OnContentSourceItemsChanged);

	if (!Hierarchy.IsSet())
	{
		RestoreSessionState();
		TableViewer = MakeTableViewer();
		ChildSlot
		[
			MakeContentPanel()
		];
		return;
	}

	checkf(Storage->IsValidRelationType(Hierarchy->NavigationHierarchy), TEXT("SNavigableContentView walks the navigation tree through NavigationHierarchy, so it must be a valid relation type."));
	checkf(!Hierarchy->NavigableConditions.IsEmpty(), TEXT("SNavigableContentView shows the rows that match NavigableConditions in the navigation tree, so the conditions must not be empty."));
	Hierarchy->NavigableConditions.Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));

	RootLocation = Storage->LookupMappedRow(Hierarchy->RootLocationDomain, Hierarchy->RootLocationKey);
	CurrentPath = BuildPathFromRoot(RootLocation);
	RestoreSessionState();

	TableViewer = MakeTableViewer();
	ChildSlot
	[
		MakeHierarchyView()
	];

	RebuildBreadcrumbs();
}

SNavigableContentView::~SNavigableContentView()
{
	if (PendingSelectionTicker.IsValid())
	{
		FTSTicker::RemoveTicker(PendingSelectionTicker);
	}
	if (!SettingsName.IsNone() && UObjectInitialized())
	{
		UNavigableContentViewSettings::Get()->SaveConfig();
	}
	SaveSessionState();
}

EAssetViewType::Type SNavigableContentView::GetViewType() const
{
	return ViewType;
}

void SNavigableContentView::SetViewType(EAssetViewType::Type InViewType)
{
	if (InViewType == ViewType || !TedsContentBrowser::Private::IsShownViewType(InViewType))
	{
		return;
	}
	TArray<UE::Editor::DataStorage::RowHandle> SelectedRows = GetSelectedAndPendingRows();
	// The next List or Column view takes the sorts of the headers
	if (TableViewer && ViewType != EAssetViewType::Tile)
	{
		HeaderSorts = ReadHeaderSorts(TableViewer.ToSharedRef());
	}

	ViewType = InViewType;
	SaveSettings();
	TableViewer = MakeTableViewer();
	TableViewerBox->SetContent(TableViewer ? TableViewer->AsWidget() : SNullWidget::NullWidget);

	// The new table viewer keeps the selection, as SAssetView does
	SelectRowsOnNextTick(MoveTemp(SelectedRows));
}

EThumbnailSize SNavigableContentView::GetThumbnailSize() const
{
	return ThumbnailSizes.FindChecked(ViewType);
}

void SNavigableContentView::SetThumbnailSize(EThumbnailSize InThumbnailSize)
{
	if (InThumbnailSize == GetThumbnailSize())
	{
		return;
	}
	ThumbnailSizes.Add(ViewType, InThumbnailSize);
	SaveSettings();
	UpdateThumbnailSizeColumns();
}

void SNavigableContentView::UpdateThumbnailSizeColumns()
{
	using namespace UE::Editor::DataStorage;

	if (!TableViewer)
	{
		return;
	}
	const RowHandle WidgetRow = TableViewer->GetWidgetRowHandle();
	if (FThumbnailSizeColumn_Experimental* ThumbnailSizeColumn = Storage->GetColumn<FThumbnailSizeColumn_Experimental>(WidgetRow))
	{
		ThumbnailSizeColumn->ThumbnailSize = GetThumbnailSize();
	}
	if (FSizeValueColumn_Experimental* SizeValueColumn = Storage->GetColumn<FSizeValueColumn_Experimental>(WidgetRow))
	{
		SizeValueColumn->SizeValue = GetThumbnailSizeValue();
	}
	// The lists read the item size only on a refresh, so the scroll bars keep the old size until then, as in SAssetView::RefreshList
	if (ViewType == EAssetViewType::Tile)
	{
		StaticCastSharedPtr<STedsTileViewer>(TableViewer)->RequestListRefresh();
	}
	else
	{
		StaticCastSharedPtr<STedsTableViewer>(TableViewer)->RequestListRefresh();
	}
}

void SNavigableContentView::ResizeThumbnails(int32 SizeSteps)
{
	const int32 NewThumbnailSize = FMath::Clamp(static_cast<int32>(GetThumbnailSize()) + SizeSteps, 0, static_cast<int32>(EThumbnailSize::MAX) - 1);
	SetThumbnailSize(static_cast<EThumbnailSize>(NewThumbnailSize));
}

void SNavigableContentView::ZoomThumbnails(int32 WheelDirection, bool bIsShiftDown)
{
	// The steps of SAssetView::OnMouseWheel: a whole size in the List and Column views or with Shift, else a smooth zoom
	// of the Grid view, which goes to the next size after 0.4 of a size past the end
	if (bIsShiftDown || ViewType != EAssetViewType::Tile)
	{
		ResizeThumbnails(WheelDirection);
		return;
	}
	const float ZoomDelta = static_cast<float>(WheelDirection) * 0.4f;
	if ((ZoomScale == 1.f && ZoomDelta > 0.f) || (ZoomScale == 0.f && ZoomDelta < 0.f))
	{
		const EThumbnailSize OldThumbnailSize = GetThumbnailSize();
		ResizeThumbnails(ZoomDelta > 0.f ? 1 : -1);
		if (GetThumbnailSize() != OldThumbnailSize)
		{
			ZoomScale = ZoomDelta > 0.f ? 0.f : 1.f;
		}
	}
	else
	{
		ZoomScale = FMath::Clamp(ZoomScale + ZoomDelta, 0.f, 1.f);
	}
	SaveSettings();
	UpdateThumbnailSizeColumns();
}

float SNavigableContentView::GetThumbnailSizeValue() const
{
	if (ViewType != EAssetViewType::Tile)
	{
		return TedsAssetDataHelper::ThumbnailSizeToBoxSize(GetThumbnailSize(), ETableViewMode::List);
	}
	// The size range of each thumbnail size of SAssetView::UpdateThumbnailSizeValue: up to the next size, and up to 160 for Huge
	const EThumbnailSize ThumbnailSize = GetThumbnailSize();
	const float MinSize = TedsAssetDataHelper::ThumbnailSizeToBoxSize(ThumbnailSize, ETableViewMode::Tile);
	const float MaxSize = ThumbnailSize == EThumbnailSize::Huge
		? TedsContentBrowser::Private::HugeTileMaxThumbnailSize
		: TedsAssetDataHelper::ThumbnailSizeToBoxSize(static_cast<EThumbnailSize>(static_cast<int32>(ThumbnailSize) + 1), ETableViewMode::Tile);
	return FMath::Lerp(MinSize, MaxSize, ZoomScale);
}

void SNavigableContentView::LoadSettings()
{
	if (SettingsName.IsNone())
	{
		return;
	}
	const FNavigableContentViewSavedSettings* Saved = UNavigableContentViewSettings::Get()->Views.Find(SettingsName);
	// Settings of another version, such as from a newer editor, keep the defaults until the view saves its own
	if (!Saved || Saved->Version != FNavigableContentViewSavedSettings::CurrentVersion)
	{
		return;
	}

	// The hidden columns and the Grid sort have no view settings, so a content source with no settings menu keeps its view type
	// and its sizes, which its user cannot change
	if (!bShowViewSettings)
	{
		for (TPair<EAssetViewType::Type, TArray<FName>>& ViewTypeColumns : HiddenColumnNames)
		{
			if (const FNavigableContentViewTypeSettings* SavedViewType = Saved->ViewTypes.Find(ViewTypeColumns.Key))
			{
				ViewTypeColumns.Value = SavedViewType->HiddenColumnNames;
			}
		}
		bSortGridDescending = Saved->bSortGridDescending;
		Search->SetSearchBadges(Saved->SearchQueries, Saved->InactiveSearchQueries);
		return;
	}

	// A value out of range, such as one from a newer editor, keeps the current one, as in SAssetView::LoadSettings
	if (Saved->ViewType >= EAssetViewType::List && Saved->ViewType <= EAssetViewType::Column)
	{
		ViewType = static_cast<EAssetViewType::Type>(Saved->ViewType);
	}
	for (TPair<EAssetViewType::Type, EThumbnailSize>& ViewTypeSize : ThumbnailSizes)
	{
		const FNavigableContentViewTypeSettings* SavedViewType = Saved->ViewTypes.Find(ViewTypeSize.Key);
		if (SavedViewType
			&& SavedViewType->ThumbnailSize >= 0
			&& SavedViewType->ThumbnailSize < static_cast<int32>(EThumbnailSize::MAX))
		{
			ViewTypeSize.Value = static_cast<EThumbnailSize>(SavedViewType->ThumbnailSize);
		}
	}
	for (TPair<EAssetViewType::Type, TArray<FName>>& ViewTypeColumns : HiddenColumnNames)
	{
		if (const FNavigableContentViewTypeSettings* SavedViewType = Saved->ViewTypes.Find(ViewTypeColumns.Key))
		{
			ViewTypeColumns.Value = SavedViewType->HiddenColumnNames;
		}
	}
	ZoomScale = FMath::Clamp(Saved->ZoomScale, 0.f, 1.f);
	bSortGridDescending = Saved->bSortGridDescending;
	Search->SetSearchBadges(Saved->SearchQueries, Saved->InactiveSearchQueries);
}

void SNavigableContentView::SaveSettings()
{
	if (SettingsName.IsNone())
	{
		return;
	}

	FNavigableContentViewSavedSettings Saved;
	Saved.Version = FNavigableContentViewSavedSettings::CurrentVersion;
	Saved.ViewType = ViewType;
	for (const TPair<EAssetViewType::Type, EThumbnailSize>& ViewTypeSize : ThumbnailSizes)
	{
		Saved.ViewTypes.FindOrAdd(ViewTypeSize.Key).ThumbnailSize = static_cast<int32>(ViewTypeSize.Value);
	}
	for (const TPair<EAssetViewType::Type, TArray<FName>>& ViewTypeColumns : HiddenColumnNames)
	{
		Saved.ViewTypes.FindOrAdd(ViewTypeColumns.Key).HiddenColumnNames = ViewTypeColumns.Value;
	}
	Saved.ZoomScale = ZoomScale;
	Saved.bSortGridDescending = bSortGridDescending;
	Saved.SearchQueries = Search->GetSearchBadgeQueries();
	Saved.InactiveSearchQueries = Search->GetInactiveSearchBadgeQueries();

	UNavigableContentViewSettings::Get()->Views.Add(SettingsName, MoveTemp(Saved));
}

void SNavigableContentView::SaveSessionState()
{
	if (SettingsName.IsNone())
	{
		return;
	}
	TedsContentBrowser::Private::KeptSearchTexts.Add(SettingsName, Search->GetSearchText().ToString());
}

void SNavigableContentView::RestoreSessionState()
{
	const FString* SearchText = SettingsName.IsNone() ? nullptr : TedsContentBrowser::Private::KeptSearchTexts.Find(SettingsName);
	if (SearchText && !SearchText->IsEmpty())
	{
		Search->SetSearchText(FText::FromString(*SearchText));
	}
}

FName SNavigableContentView::GetSettingsName() const
{
	return SettingsName;
}

FReply SNavigableContentView::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// The table viewer scrolls on a wheel without Ctrl only, so a Ctrl+wheel over it comes here
	if (bShowViewSettings
		&& MouseEvent.IsControlDown()
		&& MouseEvent.GetWheelDelta() != 0.f
		&& TableViewerBox.IsValid()
		&& TableViewerBox->GetTickSpaceGeometry().IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
	{
		ZoomThumbnails(MouseEvent.GetWheelDelta() > 0.f ? 1 : -1, MouseEvent.IsShiftDown());
		return FReply::Handled();
	}
	return SCompoundWidget::OnMouseWheel(MyGeometry, MouseEvent);
}

TSharedRef<TedsContentBrowser::Private::FContentSourceSearch> SNavigableContentView::GetSearch() const
{
	return Search.ToSharedRef();
}

void SNavigableContentView::FindColumnSearchersAndNameSorter()
{
	using namespace UE::Editor::DataStorage;

	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	if (!StorageUi)
	{
		return;
	}
	const RowHandle CellPurposeRow = StorageUi->FindPurpose(CellWidgetPurpose);
	for (const UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams& Column : Columns)
	{
		if (!Column.Type.IsValid())
		{
			continue;
		}
		TArray<TWeakObjectPtr<const UScriptStruct>> ColumnTypes = { Column.Type };
		// The first constructor only, as the table viewer picks one cell constructor for each column
		StorageUi->CreateWidgetConstructors(
			CellPurposeRow,
			IUiProvider::EMatchApproach::LongestMatch,
			ColumnTypes,
			FMetaDataView(),
			[this, StorageUi, &Column](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				TArray<TSharedPtr<const FColumnSearcherInterface>> Searchers = Constructor->ConstructColumnSearchers(Storage, StorageUi, FMetaDataView());
				if (Column.Type == NameColumn)
				{
					NameSearchers = Searchers;
					const TArray<TSharedPtr<const FColumnSorterInterface>> Sorters = Constructor->ConstructColumnSorters(Storage, StorageUi, FMetaDataView());
					NameSorter = Sorters.IsEmpty() ? nullptr : Sorters[0];
				}
				// The header of a column shows the display name of its column type, so a key of the search text names a column as its
				// header shows it
				ColumnTypesBySearchKey.FindOrAdd(FName(Column.Type->GetDisplayNameText().ToString())).Add(Column.Type);
				ColumnSearchersByType.Add(Column.Type, MoveTemp(Searchers));
				return false;
			});
	}
}

FString SNavigableContentView::ReadCellText(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	TConstArrayView<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> Searchers,
	UE::Editor::DataStorage::RowHandle Row)
{
	FString Text;
	for (const TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>& Searcher : Searchers)
	{
		Searcher->GetSearchableString(Text, Storage, Row);
		if (!Text.IsEmpty())
		{
			break;
		}
	}
	return Text;
}

FString SNavigableContentView::GetItemName(UE::Editor::DataStorage::RowHandle Row) const
{
	return ReadCellText(*Storage, NameSearchers, Row);
}

FString SNavigableContentView::GetItemPath(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;

	const TArray<RowHandle> Path = Hierarchy.IsSet() ? BuildPathFromRoot(Row) : TArray<RowHandle>();
	if (Path.IsEmpty())
	{
		return FString();
	}
	if (Path.Num() == 1)
	{
		return TEXT("/");
	}
	TStringBuilder<256> PathText;
	for (int32 Index = 1; Index < Path.Num(); ++Index)
	{
		if (Index < Path.Num() - 1 && !IsNavigableRow(Path[Index]))
		{
			return FString();
		}
		PathText << TEXT('/') << GetItemName(Path[Index]);
	}
	return FString(PathText);
}

bool SNavigableContentView::IsListedInFolder(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;

	const TArray<RowHandle> Path = Hierarchy.IsSet() && Storage->IsRowAssigned(Row) ? BuildPathFromRoot(Row) : TArray<RowHandle>();
	// Path starts with the current path, whose folders the user is in, so only the folders below the current folder can hide the row.
	// The first entry of Path is RootLocation, which lists the rows below it as a folder does
	const int32 FirstFolderBelow = FMath::Max(1, CurrentPath.Num());
	return Path.Num() > FirstFolderBelow
		&& !Storage->HasColumns<FHideRowFromUITag>(Row)
		&& Algo::AllOf(MakeArrayView(Path).Slice(FirstFolderBelow, Path.Num() - 1 - FirstFolderBelow), [this](RowHandle Folder)
		{
			return IsNavigableRow(Folder) && !Storage->HasColumns<FHideRowFromUITag>(Folder);
		});
}

void SNavigableContentView::OnContentSourceItemsChanged(TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems)
{
	// The path of a row holds the names of the rows above it, so a renamed folder changes the path of each row below it, which a
	// search text reads
	const bool bCanChangePaths = ChangedItems.IsEmpty()
		|| (Hierarchy.IsSet() && Algo::AnyOf(ChangedItems, [this](UE::Editor::DataStorage::RowHandle Row)
		{
			return !GetChildRows(Row).IsEmpty();
		}));
	// A row which the view does not show needs no sort, unless its name is in the paths of the shown rows. A change which shows a new
	// row changes the rows of the filters, which sorts them again
	if (ChangedRows && (bCanChangePaths || TedsContentBrowser::Private::IsAnyRowChanged(ChangedItems, TConstArrayView<UE::Editor::DataStorage::RowHandle>(ChangedRows->GetRows()))))
	{
		ChangedRows->MarkValuesChanged();
	}
	// A changed row can move below an item or a hidden folder with no change of the rows of all the levels
	if (AllLevelRows && (bCanChangePaths || TedsContentBrowser::Private::IsAnyRowChanged(ChangedItems, TConstArrayView<UE::Editor::DataStorage::RowHandle>(AllLevelRows->GetRows()))))
	{
		AllLevelRows->MarkValuesChanged();
	}
	// A changed value can show or hide a row in a search
	if (SearchNode)
	{
		SearchNode->RetestRows(bCanChangePaths ? TConstArrayView<UE::Editor::DataStorage::RowHandle>() : ChangedItems);
	}
	OnItemsChanged.Broadcast(ChangedItems);
}

void SNavigableContentView::OnContentBrowserSettingChanged(FName PropertyName)
{
	// The Content Browser settings broadcast NAME_None for a change from PostEditChange, so the view compares the setting which its
	// search reads instead of the name
	const bool bSearchesPaths = Hierarchy.IsSet() && GetDefault<UContentBrowserSettings>()->GetIncludeAssetPaths();
	if (TableViewer && !Search->GetSearchText().IsEmpty() && bSearchesPaths != bShownRowsSearchPaths)
	{
		UpdateShownRowsKeepingSelection(/*bHoldsLastRows=*/ true);
	}
}

void SNavigableContentView::UpdateHighlightText()
{
	if (TableViewer)
	{
		UE::Editor::DataStorage::TableViewerUtils::SetHighlightText(Storage, TableViewer->GetWidgetRowHandle(), FText::FromString(Search->GetFilteringSearchText()));
	}
}

TSharedPtr<const TedsContentBrowser::Private::FRowTextSearch> SNavigableContentView::MakeTextSearch() const
{
	const FString FilteringSearchText = Search->GetFilteringSearchText();
	if (FilteringSearchText.IsEmpty())
	{
		return nullptr;
	}
	const bool bSearchesPaths = Hierarchy.IsSet() && GetDefault<UContentBrowserSettings>()->GetIncludeAssetPaths();
	return MakeShared<const TedsContentBrowser::Private::FRowTextSearch>(FilteringSearchText, bSearchesPaths);
}

TedsContentBrowser::Private::FRowSearchText SNavigableContentView::ReadRowSearchText(
	UE::Editor::DataStorage::RowHandle Row,
	const TedsContentBrowser::Private::FRowTextSearch& TextSearch) const
{
	TedsContentBrowser::Private::FRowSearchText RowText;
	RowText.Name = GetItemName(Row);
	if (TextSearch.SearchesPaths())
	{
		RowText.Path = GetItemPath(Row);
	}
	for (const TPair<FName, TArray<TWeakObjectPtr<const UScriptStruct>>>& KeyColumns : ColumnTypesBySearchKey)
	{
		if (TextSearch.CanTestColumn(KeyColumns.Key))
		{
			// One text for each column of the key, so a value in the second column with this display name matches too
			for (const TWeakObjectPtr<const UScriptStruct>& ColumnType : KeyColumns.Value)
			{
				// A column with no text has no value, so "Size!=1" leaves out a row with no size, as an asset with no tag in SAssetView
				FString ColumnText = ReadCellText(*Storage, ColumnSearchersByType.FindChecked(ColumnType), Row);
				if (!ColumnText.IsEmpty())
				{
					RowText.ColumnTexts.Emplace(KeyColumns.Key, MoveTemp(ColumnText));
				}
			}
		}
	}
	// The path of the view, for a content source with no Path column, as the Path key of SAssetView
	const bool bTestsViewPath = Hierarchy.IsSet()
		&& !ColumnTypesBySearchKey.Contains(TedsContentBrowser::Private::PathSearchKey)
		&& TextSearch.CanTestColumn(TedsContentBrowser::Private::PathSearchKey);
	if (bTestsViewPath)
	{
		RowText.ColumnTexts.Emplace(TedsContentBrowser::Private::PathSearchKey, TextSearch.SearchesPaths() ? RowText.Path : GetItemPath(Row));
	}
	return RowText;
}

bool SNavigableContentView::IsSearching() const
{
	return SearchNode && SearchNode->IsSearching();
}

bool SNavigableContentView::IsSearchingOrSorting() const
{
	return IsSearching() || (NameSortNode && NameSortNode->IsSorting());
}

TOptional<float> SNavigableContentView::GetSearchProgress() const
{
	return SearchNode ? SearchNode->GetProgress() : 1.f;
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::GetSelectedAndPendingRows() const
{
	TArray<UE::Editor::DataStorage::RowHandle> SelectedRows = PendingSelectedRows;
	if (TableViewer)
	{
		TableViewer->ForEachSelectedRow([&SelectedRows](UE::Editor::DataStorage::RowHandle Row)
		{
			SelectedRows.AddUnique(Row);
		});
	}
	return SelectedRows;
}

void SNavigableContentView::UpdateShownRowsKeepingSelection(bool bHoldsLastRows)
{
	if (!TableViewer)
	{
		return;
	}
	TArray<UE::Editor::DataStorage::RowHandle> SelectedRows = GetSelectedAndPendingRows();
	const TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> LastRows = ShownRows;
	UpdateShownRows();
	// The table viewer keeps the last rows until the new search and sort end, so the list does not empty on each typed letter
	if (bHoldsLastRows && LastRows && !LastRows->GetRows().IsEmpty())
	{
		ShownRows = MakeShared<TedsContentBrowser::Private::FHeldRowsNode>(ShownRows, LastRows->GetRows(),
			[Searching = SearchNode, Sorting = NameSortNode]()
			{
				return (Searching && Searching->IsSearching()) || (Sorting && Sorting->IsSorting());
			});
	}
	TableViewer->SetQueryStack(ShownRows);
	// The table viewer drops each selected row which the new query stack has not listed yet, such as during a search over several
	// frames, so the selection waits for the rows, as SAssetView selects its items again after each sort
	SelectRowsOnNextTick(MoveTemp(SelectedRows));
}

void SNavigableContentView::SelectRowsOnNextTick(TArray<UE::Editor::DataStorage::RowHandle> Rows)
{
	if (PendingSelectionTicker.IsValid())
	{
		FTSTicker::RemoveTicker(PendingSelectionTicker);
		PendingSelectionTicker.Reset();
	}
	PendingSelectedRows = MoveTemp(Rows);
	if (PendingSelectedRows.IsEmpty())
	{
		return;
	}
	// The ticker tries again on the next ticks until the table viewer lists the rows, for a query which takes more than one
	// tick, and stops MaxTicks after the end of the search and the sort, which list the rows late
	constexpr int32 MaxTicks = 30;
	PendingSelectionTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSPLambda(this, [this, TicksLeft = MaxTicks](float) mutable
	{
		bool bAreRowsSelected = true;
		bool bIsScrolled = false;
		if (TableViewer)
		{
			for (const UE::Editor::DataStorage::RowHandle Row : PendingSelectedRows)
			{
				if (Storage->IsRowAvailable(Row) && !TableViewer->IsSelected(Row))
				{
					// Selects only a listed row, as the next refresh of the table viewer drops each selected row not in its list
					const bool bIsListed = ShownRows && ShownRows->GetRows().Contains(Row);
					if (bIsListed)
					{
						TableViewer->SetSelection(Row, /*bSelected=*/ true, ESelectInfo::Direct);
						// As SAssetView scrolls to the first item which it syncs to. The table viewer may have refreshed already, as after
						// a view switch, and then only the direct scroll reaches the row
						if (!bIsScrolled)
						{
							TableViewer->ScrollIntoView(Row);
							TableViewer->ScrollIntoViewAfterRefresh(Row);
							bIsScrolled = true;
						}
					}
					bAreRowsSelected &= bIsListed && TableViewer->IsSelected(Row);
				}
			}
		}
		if (!IsSearchingOrSorting())
		{
			--TicksLeft;
		}
		// The held rows of a changed search keep the row selected until the new rows replace them, which can drop it
		const bool bTryAgain = IsSearchingOrSorting() || (!bAreRowsSelected && TicksLeft > 0);
		if (!bTryAgain)
		{
			PendingSelectedRows.Reset();
			PendingSelectionTicker.Reset();
		}
		return bTryAgain;
	}));
}

FReply SNavigableContentView::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// A click in the table viewer replaces the selection which waits for its rows
	if (TableViewerBox && TableViewerBox->GetTickSpaceGeometry().IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
	{
		SelectRowsOnNextTick({});
	}
	return FReply::Unhandled();
}

FReply SNavigableContentView::OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (TableViewer && TableViewer->AsWidget()->HasFocusedDescendants())
	{
		SelectRowsOnNextTick({});
	}
	return FReply::Unhandled();
}

FText SNavigableContentView::GetSearchHintText() const
{
	if (CurrentPath.IsEmpty())
	{
		return LOCTEXT("SearchHint", "Search");
	}
	// The current folder, as the hint of SContentBrowser for the selected folder of SPathView
	return FText::Format(LOCTEXT("SearchFolderHint", "Search {0}"), GetCrumbLabel(CurrentPath.Last()));
}

FText SNavigableContentView::FormatItemCountText(int32 ItemCount, int32 SelectedCount)
{
	// The texts of SAssetView::GetAssetCountText
	if (SelectedCount == 0)
	{
		return ItemCount == 1
			? LOCTEXT("AssetCountLabelSingular", "1 item")
			: FText::Format(LOCTEXT("AssetCountLabelPlural", "{0} items"), FText::AsNumber(ItemCount));
	}
	return ItemCount == 1
		? FText::Format(LOCTEXT("AssetCountLabelSingularPlusSelection", "1 item ({0} selected)"), FText::AsNumber(SelectedCount))
		: FText::Format(LOCTEXT("AssetCountLabelPluralPlusSelection", "{0} items ({1} selected)"), FText::AsNumber(ItemCount), FText::AsNumber(SelectedCount));
}

FText SNavigableContentView::GetItemCountText() const
{
	int32 SelectedCount = 0;
	if (TableViewer)
	{
		TableViewer->ForEachSelectedRow([&SelectedCount](UE::Editor::DataStorage::RowHandle)
		{
			++SelectedCount;
		});
	}
	return FormatItemCountText(ShownRows ? ShownRows->GetRows().Num() : 0, SelectedCount);
}

TSharedPtr<UE::Editor::DataStorage::ITableViewer> SNavigableContentView::MakeTableViewer()
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<ITableViewer> NewTableViewer;
	switch (ViewType)
	{
		case EAssetViewType::List:
		case EAssetViewType::Column:
			NewTableViewer = MakeListTableViewer();
			break;
		case EAssetViewType::Tile:
		{
			using UE::Editor::ContentBrowser::FTedsContentBrowserViewExtender;
			UpdateShownRows();
			NewTableViewer = SNew(STedsTileViewer)
				.QueryStack(ShownRows)
				.WidgetPurpose(TileWidgetPurpose)
				.SelectionMode(ESelectionMode::Multi)
				.ItemAlignment(EListItemAlignment::LeftAligned)
				.TileStyle(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("ContentBrowser.AssetListView.TileTableRow"))
				.GenerateRowToolTip(true)
				// The arrow cursor, because the tiles of STedsTileViewer have no drag and drop
				.AllowDragging(false)
				.ItemWidth(TAttribute<float>::CreateSPLambda(this, [this]()
				{
					return GetThumbnailSizeValue() + FTedsContentBrowserViewExtender::TedsTileViewWidthPadding;
				}))
				.ItemHeight(TAttribute<float>::CreateSPLambda(this, [this]()
				{
					// A tiny tile has no name area, as in FTedsContentBrowserViewExtender. The tile of a content source has a name area of
					// two lines, in place of the name area of SAssetTileItem
					const float NameAreaHeight = GetThumbnailSize() == EThumbnailSize::Tiny
						? 0.f
						: FTedsContentBrowserViewExtender::TedsTileViewTypeNameHeight
							- FContentBrowserTileViewWidgetConstructor::GetNameAreaHeight(/*bIsContentSourceView=*/ false)
							+ FContentBrowserTileViewWidgetConstructor::GetNameAreaHeight(/*bIsContentSourceView=*/ true);
					return GetThumbnailSizeValue() + NameAreaHeight + FTedsContentBrowserViewExtender::TedsTileViewHeightPadding;
				}));
			break;
		}
		default:
			ensureMsgf(false, TEXT("SNavigableContentView supports only the Tile, the List and the Column view types."));
			break;
	}

	if (NewTableViewer)
	{
		const RowHandle WidgetRow = NewTableViewer->GetWidgetRowHandle();
		Storage->AddColumn(WidgetRow, MakeViewParamsColumn());
		// The size of the thumbnails of the view. The cells of a list without view settings keep their own size
		if (ViewType == EAssetViewType::Tile || bShowViewSettings)
		{
			Storage->ChangeColumns(WidgetRow)
				.AddData(FThumbnailSizeColumn_Experimental{ .ThumbnailSize = GetThumbnailSize() },
					FSizeValueColumn_Experimental{ .SizeValue = GetThumbnailSizeValue() })
				.Commit();
		}
		TableViewerUtils::SetHighlightText(Storage, WidgetRow, FText::FromString(Search->GetFilteringSearchText()));
		BindTableViewerDoubleClick(WidgetRow);
		BindContextMenu(NewTableViewer.ToSharedRef());
	}
	return NewTableViewer;
}

TSharedRef<UE::Editor::DataStorage::ITableViewer> SNavigableContentView::MakeListTableViewer()
{
	using namespace UE::Editor::DataStorage;

	TArray<TWeakObjectPtr<const UScriptStruct>> ColumnTypes;
	TArray<TSharedPtr<FColumnMetaData>> ColumnMetaData;
	for (const UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams& Column : Columns)
	{
		ColumnTypes.Add(Column.Type);
		if (!Column.bCanBeHidden && Column.Type.IsValid())
		{
			const TSharedRef<FColumnMetaData> CannotBeHiddenMetaData = MakeShared<FColumnMetaData>(Column.Type.Get(), FColumnMetaData::EFlags::None);
			CannotBeHiddenMetaData->AddImmutableData(ColumnCanBeHiddenName, false);
			ColumnMetaData.Add(CannotBeHiddenMetaData);
		}
	}

	// The header shows the arrow of the sort which ApplyHeaderSorts gives a new table viewer only when it reads the sort state of the
	// column, as a header which was not clicked shows no arrow
	const TSharedPtr<UE::Editor::DataStorage::FMetaData> GenericMetaData = MakeShared<UE::Editor::DataStorage::FMetaData>();
	GenericMetaData->AddImmutableData("bPersistManualSort", true);

	UpdateShownRows();
	const TSharedRef<STedsTableViewer> NewTableViewer = SNew(STedsTableViewer)
		.QueryStack(ShownRows)
		.CellWidgetPurpose(CellWidgetPurpose)
		.Columns(MoveTemp(ColumnTypes))
		.GenericMetaData(GenericMetaData)
		.ColumnMetaData(MoveTemp(ColumnMetaData))
		.ListSelectionMode(ESelectionMode::Multi)
		// The rows of a content source without view settings keep the height and the tooltips of their own widgets
		.GenerateRowToolTip(bShowViewSettings)
		.ItemHeight(bShowViewSettings ? TAttribute<float>::CreateSP(this, &SNavigableContentView::GetThumbnailSizeValue) : TAttribute<float>())
		.ItemPadding(bShowViewSettings
			? TAttribute<FMargin>::CreateSPLambda(this, [this]()
			{
				return TedsAssetDataHelper::ThumbnailSizeToPadding(GetThumbnailSize());
			})
			: TAttribute<FMargin>(FMargin(0.f)))
		.HiddenColumnNames(HiddenColumnNames.FindRef(ViewType))
		.OnHiddenColumnsChanged(FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			// Only the table viewer of the current view type shows columns to hide
			HiddenColumnNames.Add(ViewType, StaticCastSharedPtr<STedsTableViewer>(TableViewer)->GetHiddenColumnNames());
			SaveSettings();
		}));
	ApplyHeaderSorts(NewTableViewer, HeaderSorts);
	return NewTableViewer;
}

TArray<TedsContentBrowser::Private::FHeaderColumnSort> SNavigableContentView::ReadHeaderSorts(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer)
{
	TArray<TedsContentBrowser::Private::FHeaderColumnSort> Sorts;
	const TSharedPtr<SHeaderRow> HeaderRow = TedsContentBrowser::Private::FindHeaderRow(Viewer->AsWidget());
	if (!HeaderRow)
	{
		return Sorts;
	}
	for (const SHeaderRow::FColumn& Column : HeaderRow->GetColumns())
	{
		const EColumnSortMode::Type Mode = Column.SortMode.Get();
		if (Mode != EColumnSortMode::None)
		{
			Sorts.Add({ .ColumnId = Column.ColumnId, .Priority = Column.SortPriority.Get(), .Mode = Mode });
		}
	}
	// The primary sort first, as it resets the secondary sort
	Algo::StableSortBy(Sorts, &TedsContentBrowser::Private::FHeaderColumnSort::Priority);
	return Sorts;
}

void SNavigableContentView::ApplyHeaderSorts(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer, TConstArrayView<TedsContentBrowser::Private::FHeaderColumnSort> Sorts)
{
	const TSharedPtr<SHeaderRow> HeaderRow = Sorts.IsEmpty() ? nullptr : TedsContentBrowser::Private::FindHeaderRow(Viewer->AsWidget());
	if (!HeaderRow)
	{
		return;
	}
	for (const TedsContentBrowser::Private::FHeaderColumnSort& Sort : Sorts)
	{
		// The columns of both views come from the same column types, so they have the same ids. A column with several sorters sorts by
		// its first sorter
		for (const SHeaderRow::FColumn& Column : HeaderRow->GetColumns())
		{
			if (Column.ColumnId == Sort.ColumnId)
			{
				Column.OnSortModeChanged.ExecuteIfBound(Sort.Priority, Sort.ColumnId, Sort.Mode);
				break;
			}
		}
	}
}

void SNavigableContentView::UpdateShownRows()
{
	ShownRows = MakeTableViewerQueryStack();
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeTableViewerQueryStack()
{
	using namespace UE::Editor::DataStorage;

	NameSortNode.Reset();
	SearchNode.Reset();
	AllLevelRows.Reset();
	ChangedRows.Reset();
	// A relation condition with InvalidRowHandle matches every row, so the view shows no row with no current row, such as while the
	// root is not mapped
	if (Hierarchy.IsSet() && CurrentPath.IsEmpty())
	{
		return MakeShared<QueryStack::FRowArrayNode>();
	}

	const TSharedPtr<const TedsContentBrowser::Private::FRowTextSearch> TextSearch = MakeTextSearch();
	bShownRowsSearchPaths = TextSearch && TextSearch->SearchesPaths();
	TedsContentBrowser::Private::FSearchBadgeFilters BadgeFilters = Search->MakeSearchBadgeFilters(QueryDescription);
	// A search, or a badge which shows its rows, lists the rows of all the levels below the current folder, as SAssetView does.
	// Badges which only hide rows keep the rows of the current folder
	const bool bListsAllLevels = Hierarchy.IsSet() && (TextSearch.IsValid() || Search->HasShowingSearchBadge());
	FQueryDescription Query = QueryDescription;
	// The badges with conditions filter in the query, so TEDS tests each table once
	if (BadgeFilters.QueryConditions.IsSet())
	{
		Query.Conditions = Query.Conditions.IsSet()
			? Query.Conditions.GetValue() && BadgeFilters.QueryConditions.GetValue()
			: BadgeFilters.QueryConditions.GetValue();
		Query.Conditions->Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));
	}
	if (Hierarchy.IsSet())
	{
		if (!bListsAllLevels)
		{
			Query.RelationConditions.Add({ .RelationType = Hierarchy->NavigationHierarchy, .Role = FQueryDescription::ERelationRole::Subject, .TargetRow = CurrentPath.Last() });
		}
		else
		{
			Query.DescendantOfConditions.Add({ .RelationType = Hierarchy->NavigationHierarchy, .ReferenceRow = CurrentPath.Last() });
		}
	}

	// The query runs again on each update, because a row can pass ExcludedItems with no change in its table
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query)),
		QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
	if (ExcludedItems)
	{
		Rows = MakeShared<QueryStack::FRowFilterNode>(Storage,
			Rows,
			[ExcludedItems = ExcludedItems](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
			{
				return !ExcludedItems(Context.GetCurrentRow());
			});
	}
	// The table viewer hides these rows too, so the item count leaves them out
	Rows = MakeShared<QueryStack::FRowFilterNode>(Storage,
		Rows,
		[](Queries::TConstQueryContext<Queries::CurrentRowInfo, Queries::CurrentTableInfo> Context)
		{
			return !Context.CurrentTableHasColumns<FHideRowFromUITag>();
		});
	if (bListsAllLevels)
	{
		// The rows of all the levels also hold the rows inside an item and the rows of a hidden folder, which no folder of the view
		// lists. The query gives its rows a new revision on each update, so the filter walks the path of each row only when the rows
		// change, or when OnContentSourceItemsChanged names a row which can move a row below an item or a hidden folder. The filters
		// above test only the row itself, so they run on each update
		AllLevelRows = MakeShared<TedsContentBrowser::Private::FChangedRowsNode>(Rows, FSimpleDelegate());
		Rows = MakeShared<QueryStack::FRowFilterNode>(Storage,
			AllLevelRows.ToSharedRef(),
			[WeakView = TWeakPtr<SNavigableContentView>(SharedThis(this))](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
			{
				const TSharedPtr<SNavigableContentView> PinnedView = WeakView.Pin();
				return !PinnedView || PinnedView->IsListedInFolder(Context.GetCurrentRow());
			});
	}
	if (TextSearch || BadgeFilters.HasRowFilters())
	{
		// The search keeps the result of each row while the row stays in the rows above it, so it tests only new rows, and the rows
		// which OnContentSourceItemsChanged names
		Rows = MakeShared<TedsContentBrowser::Private::FChangedRowsNode>(Rows, FSimpleDelegate());
		TFunction<bool(RowHandle)> PassesBadges;
		if (BadgeFilters.HasRowFilters())
		{
			PassesBadges = [BadgeFilters = MoveTemp(BadgeFilters)](RowHandle Row)
			{
				return BadgeFilters.PassesFilters(Row);
			};
		}
		TFunction<TedsContentBrowser::Private::FRowSearchText(RowHandle)> ReadSearchedText;
		if (TextSearch)
		{
			// The search node calls it on the game thread, in the updates of the table viewer of this view
			ReadSearchedText = [WeakView = TWeakPtr<SNavigableContentView>(SharedThis(this)), TextSearch](RowHandle Row)
			{
				const TSharedPtr<SNavigableContentView> PinnedView = WeakView.Pin();
				return PinnedView ? PinnedView->ReadRowSearchText(Row, *TextSearch) : TedsContentBrowser::Private::FRowSearchText();
			};
		}
		SearchNode = MakeShared<TedsContentBrowser::Private::FRowSearchNode>(Rows, *Storage, TextSearch, MoveTemp(ReadSearchedText), MoveTemp(PassesBadges));
		Rows = SearchNode.ToSharedRef();
	}
	// The query gives its rows a new revision on each update, and a new revision starts the sort again, so a sort which takes more
	// than one update would never end. The sort runs again only when the rows change, or when OnContentSourceItemsChanged names a
	// shown row
	ChangedRows = MakeShared<TedsContentBrowser::Private::FChangedRowsNode>(Rows, FSimpleDelegate());
	Rows = ChangedRows.ToSharedRef();
	// The flat views sort by name too, as SAssetView
	if (NameSorter)
	{
		NameSortNode = MakeShared<QueryStack::FRowSortNode>(*Storage, Rows, NameSorter);
		Rows = NameSortNode.ToSharedRef();
		// Descending reverses the whole order, the folders last, as SAssetView
		if (ViewType == EAssetViewType::Tile && bSortGridDescending)
		{
			Rows = MakeShared<QueryStack::FRowOrderInversionNode>(Rows, /*bInIsEnabled=*/ true);
		}
	}
	return Rows;
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeNavigationTreeQueryStack() const
{
	using namespace UE::Editor::DataStorage;
	// IsDescendantOf an invalid row matches every row, so the tree is empty while the root is not mapped
	if (!Storage->IsRowAvailable(RootLocation))
	{
		return MakeShared<QueryStack::FRowArrayNode>();
	}
	// RefreshOnUpdate, because ForceRefreshOnUpdate rebuilds the tree and runs OnNavigableRowsChanged every frame
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage,
			Queries::Select()
				.Where(Hierarchy->NavigableConditions && Queries::IsDescendantOf(Hierarchy->NavigationHierarchy, RootLocation))
				.Compile()),
		QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
	// The tree is sorted again only when its rows change, because RefreshOnUpdate runs the query again only when a table
	// of the query gains or loses a row. A folder row which changes its name in place keeps its old position until then
	if (!NameSorter)
	{
		return Rows;
	}
	return MakeShared<QueryStack::FRowSortNode>(*Storage, Rows, NameSorter);
}

void SNavigableContentView::BindTableViewerDoubleClick(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;
	if (FWidgetDoubleClickedColumn* DoubleClickedColumn = Storage->GetColumn<FWidgetDoubleClickedColumn>(WidgetRow))
	{
		DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
		DoubleClickedColumn->OnMouseButtonDoubleClick->BindSPLambda(this, [this](FTedsRowHandle Row)
		{
			if (IsNavigableRow(Row))
			{
				NavigateTo(Row);
			}
			else
			{
				ContentSource->OnItemDoubleClicked(Row);
			}
		});
	}
}

void SNavigableContentView::BindContextMenu(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer)
{
	using namespace UE::Editor::DataStorage;
	if (FWidgetContextMenuColumn* ContextMenuColumn = Storage->GetColumn<FWidgetContextMenuColumn>(Viewer->GetWidgetRowHandle()))
	{
		ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
		ContextMenuColumn->OnContextMenuOpening->BindSPLambda(this, [this, WeakViewer = TWeakPtr<ITableViewer>(Viewer)]() -> TSharedPtr<SWidget>
		{
			const TSharedPtr<ITableViewer> PinnedViewer = WeakViewer.Pin();
			if (!PinnedViewer)
			{
				return nullptr;
			}
			TArray<RowHandle, TInlineAllocator<8>> SelectedRows;
			PinnedViewer->ForEachSelectedRow([&SelectedRows](RowHandle Row)
			{
				SelectedRows.Add(Row);
			});
			return MakeItemContextMenu(SelectedRows);
		});
	}
}

TSharedPtr<SWidget> SNavigableContentView::MakeItemContextMenu(TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows) const
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
	return ContentSource->FillItemContextMenu(MenuBuilder, SelectedRows) ? MenuBuilder.MakeWidget() : TSharedPtr<SWidget>();
}

TSharedRef<SWidget> SNavigableContentView::MakeHierarchyView()
{
	using namespace UE::Editor::DataStorage;

	SAssignNew(NavigationTree, SHierarchyViewer, MakeShared<FRelationTypeHierarchyViewerData>(Hierarchy->NavigationHierarchy))
		.AllNodeProvider(MakeNavigationTreeQueryStack())
		.HeaderRowVisibility(EVisibility::Collapsed)
		.ExpanderPlacement(EHierarchyViewerExpanderPlacement::BeforeRowContent)
		.ExpandNewRows(false)
		.OnSelectionChanged(this, &SNavigableContentView::OnNavigationTreeSelectionChanged)
		.OnModelChanged(this, &SNavigableContentView::OnNavigableRowsChanged);
	Storage->AddColumn(NavigationTree->GetWidgetRowHandle(), MakeViewParamsColumn());

	// The tree shows one widget for each row, as STedsTileViewer shows its tiles, and not a widget for a column, because the
	// navigable rows of a content source can have any columns
	if (IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName))
	{
		StorageUi->CreateWidgetConstructors(
			StorageUi->FindPurpose(UNavigationTreeRowWidgetFactory::GetWidgetPurpose()),
			FMetaDataView(),
			[this](IUiProvider::FWidgetConstructorPtr RowWidgetConstructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> /*MatchedColumns*/)
			{
				NavigationTree->AddCustomRowWidget(MakeShared<FTedsTableViewerColumn>(TEXT("NavigationTreeRow"), RowWidgetConstructor));
				return false;
			});
	}

	TSharedRef<SVerticalBox> TreePanelContent = SNew(SVerticalBox);
	if (!Hierarchy->TreeTitle.IsEmpty())
	{
		TreePanelContent->AddSlot()
			.AutoHeight()
			.Padding(8.f, 6.f)
			[
				SNew(STextBlock)
				.Text(Hierarchy->TreeTitle)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			];
	}
	TreePanelContent->AddSlot()
		.FillHeight(1.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
			.Padding(2.f)
			[
				NavigationTree.ToSharedRef()
			]
		];

	return SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		.Visibility(this, &SNavigableContentView::GetHierarchyViewVisibility)
		+ SSplitter::Slot()
		.Value(TedsContentBrowser::Private::NavigationTreeSlotSize)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(0.f)
			[
				TreePanelContent
			]
		]
		+ SSplitter::Slot()
		.Value(TedsContentBrowser::Private::TableViewerSlotSize)
		[
			MakeContentPanel()
		];
}

SNavigableContentView::FPanelWidgets SNavigableContentView::MakePanel(const UE::Editor::DataStorage::IUiProvider::FPurposeID& Purpose)
{
	using namespace UE::Editor::DataStorage;

	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	if (!StorageUi)
	{
		return { .Container = SNullWidget::NullWidget };
	}
	IUiProvider::FWidgetConstructorPtr PanelConstructor;
	StorageUi->CreateWidgetConstructors(StorageUi->FindPurpose(Purpose), FMetaDataView(),
		[&PanelConstructor](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
		{
			PanelConstructor = MoveTemp(Constructor);
			return false;
		});
	if (!PanelConstructor)
	{
		return { .Container = SNullWidget::NullWidget };
	}
	// The widget table removes the widget row with its widget
	const RowHandle WidgetRow = Storage->AddRow(StorageUi->GetWidgetTable());
	Storage->ChangeColumns(WidgetRow).AddData(FNavigableContentViewColumn{ .View = SharedThis(this) }).Commit();
	const TSharedPtr<SWidget> Container = StorageUi->ConstructWidget(WidgetRow, *PanelConstructor, FMetaDataView());
	if (!Container)
	{
		Storage->RemoveRow(WidgetRow);
		return { .Container = SNullWidget::NullWidget };
	}
	const FTypedElementSlateWidgetReferenceColumn* WidgetReference = Storage->GetColumn<FTypedElementSlateWidgetReferenceColumn>(WidgetRow);
	return { .Container = Container.ToSharedRef(), .Panel = WidgetReference ? WidgetReference->Widget : TWeakPtr<SWidget>() };
}

TSharedRef<SWidget> SNavigableContentView::MakeContentPanel()
{
	using namespace UE::Editor::DataStorage;

	SAssignNew(TableViewerBox, SBox)
	[
		TableViewer ? TableViewer->AsWidget() : SNullWidget::NullWidget
	];

	TSharedRef<SVerticalBox> ContentPanel = SNew(SVerticalBox);
	const bool bHasToolbar = Hierarchy.IsSet() || bShowViewSettings;
	if (bHasToolbar)
	{
		TSharedRef<SHorizontalBox> Toolbar = SNew(SHorizontalBox);
		if (Hierarchy.IsSet())
		{
			Toolbar->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Text(LOCTEXT("UpButton", "Up"))
					.IsEnabled(this, &SNavigableContentView::CanNavigateUp)
					.OnClicked(this, &SNavigableContentView::OnNavigateUpClicked)
				];
			Toolbar->AddSlot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SAssignNew(BreadcrumbTrail, SBreadcrumbTrail<RowHandle>)
					// RebuildBreadcrumbs pushes the whole trail on each navigation, so a click must not
					// pop the crumbs after the one clicked.
					.PersistentBreadcrumbs(true)
					.OnCrumbClicked(this, &SNavigableContentView::OnBreadcrumbClicked)
					.HasCrumbMenuContent(this, &SNavigableContentView::CrumbHasNavigableChildRows)
					.GetCrumbMenuContent(this, &SNavigableContentView::MakeCrumbMenu)
				];
		}
		else
		{
			Toolbar->AddSlot()
				.FillWidth(1.f)
				[
					SNew(SSpacer)
				];
		}
		if (bShowViewSettings)
		{
			Toolbar->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					// The view options button of SContentBrowser: the gear icon only
					SNew(SComboButton)
					.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButtonWithIcon"))
					.OnGetMenuContent(this, &SNavigableContentView::MakeSettingsMenu)
					.HasDownArrow(false)
					.ToolTipText(LOCTEXT("SettingsButtonToolTip", "View Options"))
					.ButtonContent()
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				];
		}
		ContentPanel->AddSlot()
			.AutoHeight()
			.Padding(3.f, 4.f, 3.f, 0.f)
			[
				Toolbar
			];
	}
	const FPanelWidgets SearchWidgets = MakePanel(UNavigableContentViewPanelFactory::GetSearchPanelPurpose());
	SearchPanel = SearchWidgets.Panel;
	// The paddings of SContentBrowser: its toolbar border (3, 4), the rows of its toolbar 2 apart, and its asset view 2 from the sides
	ContentPanel->AddSlot()
		.AutoHeight()
		.Padding(3.f, bHasToolbar ? 2.f : 4.f, 3.f, 4.f)
		[
			SNew(SHorizontalBox)
			// The filter button and the search box of SContentBrowser
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SearchWidgets.Container
			]
			// The Sort button of the Content Browser after the search box, only in the Grid view, which has no column headers
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SComboButton)
				.Visibility_Lambda([this]()
				{
					return (NameSorter && ViewType == EAssetViewType::Tile) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.ToolTipText(LOCTEXT("SortButtonToolTip", "Sort the items"))
				.OnGetMenuContent(this, &SNavigableContentView::MakeSortMenu)
				.ButtonContent()
				[
					SNew(SImage)
					.Image_Lambda([this]()
					{
						return FAppStyle::GetBrush(bSortGridDescending ? "Icons.SortUp" : "Icons.SortDown");
					})
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];
	// The progress bar of SAssetView above its items, while the search tests the rows
	ContentPanel->AddSlot()
		.AutoHeight()
		.Padding(2.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				return IsSearching() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			})
			.HeightOverride(2.f)
			[
				SNew(SProgressBar)
				.Percent(this, &SNavigableContentView::GetSearchProgress)
				.BorderPadding(FVector2D(0.f, 0.f))
			]
		];
	ContentPanel->AddSlot()
		.FillHeight(1.f)
		.Padding(2.f, 0.f)
		[
			TableViewerBox.ToSharedRef()
		];
	// The item count at the bottom of SContentBrowser, with its paddings
	ContentPanel->AddSlot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(3.f)
			[
				SNew(SBox)
				.Padding(4.f, 0.f, 4.f, 0.f)
				[
					SNew(STextBlock)
					.Text(this, &SNavigableContentView::GetItemCountText)
				]
			]
		];
	return ContentPanel;
}

TSharedRef<SWidget> SNavigableContentView::MakeSortMenu()
{
	// The texts of SAssetView::PopulateSortingButtonMenu. Size is left out, because IContentSource gives no size of a row.
	// Name is the only option, so its entry only shows that it is selected
	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	MenuBuilder.BeginSection("SortBy", LOCTEXT("SortByHeading", "Sort By"));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("SortByOptionLabel_Name", "Name"),
		FText::Format(LOCTEXT("SortByOptionTooltip", "Sorts the items by {0}"), LOCTEXT("SortByOptionLabel_Name", "Name")),
		FSlateIcon(),
		FUIAction(FExecuteAction(), FCanExecuteAction(), FIsActionChecked::CreateLambda([]()
		{
			return true;
		})),
		NAME_None,
		EUserInterfaceActionType::RadioButton);
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("SortType", LOCTEXT("SortTypeHeading", "Sort Type"));
	auto AddSortTypeEntry = [this, &MenuBuilder](bool bDescending, const FText& Label, const FText& ToolTip)
	{
		MenuBuilder.AddMenuEntry(
			Label,
			ToolTip,
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SNavigableContentView::SetSortGridDescending, bDescending),
				FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this, bDescending]()
				{
					return bSortGridDescending == bDescending;
				})),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	};
	AddSortTypeEntry(false, LOCTEXT("SortTypeAscending", "Ascending"), LOCTEXT("SortTypeAscendingTooltip", "Sort the items in Ascending order"));
	AddSortTypeEntry(true, LOCTEXT("SortTypeDescending", "Descending"), LOCTEXT("SortTypeDescendingTooltip", "Sort the items in Descending order"));
	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

void SNavigableContentView::SetSortGridDescending(bool bDescending)
{
	if (bSortGridDescending == bDescending)
	{
		return;
	}
	bSortGridDescending = bDescending;
	UpdateShownRowsKeepingSelection(/*bHoldsLastRows=*/ true);
	SaveSettings();
}

TSharedRef<SWidget> SNavigableContentView::MakeSettingsMenu()
{
	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);

	// The entries and the texts of the View Type section of the settings menu of SAssetView
	MenuBuilder.BeginSection("AssetViewType", LOCTEXT("ViewTypeHeading", "View Type"));
	auto AddViewTypeEntry = [this, &MenuBuilder](EAssetViewType::Type EntryViewType, const FText& Label, const FText& ToolTip)
	{
		MenuBuilder.AddMenuEntry(
			Label,
			ToolTip,
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SNavigableContentView::SetViewType, EntryViewType),
				FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this, EntryViewType]()
				{
					return ViewType == EntryViewType;
				})),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	};
	AddViewTypeEntry(EAssetViewType::Tile, LOCTEXT("GridViewType", "Grid"), LOCTEXT("GridViewTypeToolTip", "View assets as tiles in a grid."));
	AddViewTypeEntry(EAssetViewType::List, LOCTEXT("ListViewType", "List"), LOCTEXT("ListViewTypeToolTip", "View assets in a list with thumbnails."));
	AddViewTypeEntry(EAssetViewType::Column, LOCTEXT("ColumnViewType", "Column"), LOCTEXT("ColumnViewTypeToolTip", "View assets in a list with columns of details."));
	MenuBuilder.EndSection();

	// The Thumbnails section of the settings menu of SAssetView, with the sizes of the current view type
	MenuBuilder.BeginSection("AssetThumbnails", LOCTEXT("ThumbnailsHeading", "Thumbnails"));
	MenuBuilder.AddSubMenu(
		LOCTEXT("ThumbnailSizeMenu", "Thumbnail Size"),
		LOCTEXT("ThumbnailSizeMenuToolTip", "Adjust the size of thumbnails."),
		FNewMenuDelegate::CreateSPLambda(this, [this](FMenuBuilder& SubMenuBuilder)
		{
			for (int32 SizeIndex = 0; SizeIndex < static_cast<int32>(EThumbnailSize::MAX); ++SizeIndex)
			{
				const EThumbnailSize EntryThumbnailSize = static_cast<EThumbnailSize>(SizeIndex);
				SubMenuBuilder.AddMenuEntry(
					TedsAssetDataHelper::ThumbnailSizeToDisplayName(EntryThumbnailSize),
					FText::GetEmpty(),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSP(this, &SNavigableContentView::SetThumbnailSize, EntryThumbnailSize),
						FCanExecuteAction(),
						FIsActionChecked::CreateSPLambda(this, [this, EntryThumbnailSize]()
						{
							return GetThumbnailSize() == EntryThumbnailSize;
						})),
					NAME_None,
					EUserInterfaceActionType::RadioButton);
			}
		}));
	MenuBuilder.EndSection();

	// The Search Path entry of SAssetView, which toggles the same setting of the Content Browser. Search Type Names is left out,
	// because the type is a column of the content source, which its key searches, and Search Collection Names, because a content
	// source has no collections
	if (Hierarchy.IsSet())
	{
		MenuBuilder.BeginSection("AssetViewSearch", LOCTEXT("SearchHeading", "Search"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("IncludeAssetPathOption", "Search Path"),
			LOCTEXT("IncludeAssetPathOptionTooltip", "Include entire path in search criteria?"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([]()
				{
					UContentBrowserSettings* ContentBrowserSettings = GetMutableDefault<UContentBrowserSettings>();
					ContentBrowserSettings->SetIncludeAssetPaths(!ContentBrowserSettings->GetIncludeAssetPaths());
					ContentBrowserSettings->PostEditChange();
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([]()
				{
					return GetDefault<UContentBrowserSettings>()->GetIncludeAssetPaths();
				})),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

FContentSourceViewParamsColumn SNavigableContentView::MakeViewParamsColumn() const
{
	FContentSourceViewParamsColumn ViewParamsColumn;
	if (Hierarchy.IsSet())
	{
		ViewParamsColumn.NavigableConditions = Hierarchy->NavigableConditions;
		ViewParamsColumn.FolderColor = Hierarchy->FolderColor;
	}
	return ViewParamsColumn;
}

void SNavigableContentView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	using namespace UE::Editor::DataStorage;
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (!Hierarchy.IsSet())
	{
		return;
	}

	const RowHandle MappedRoot = Storage->LookupMappedRow(Hierarchy->RootLocationDomain, Hierarchy->RootLocationKey);
	if (MappedRoot != RootLocation)
	{
		RootLocation = MappedRoot;
		NavigationTree->SetQueryStack(MakeNavigationTreeQueryStack());
		NavigateTo(RootLocation);
	}
}

void SNavigableContentView::OnNavigableRowsChanged()
{
	using namespace UE::Editor::DataStorage;

	// The navigable rows have changed: a row can be gone, no longer navigable, or under a new parent. We stay on the
	// deepest row of CurrentPath that is still navigable, at its new place if it moved. RootLocation stays, even when it
	// does not match NavigableConditions.
	for (int32 Index = CurrentPath.Num() - 1; Index > 0; --Index)
	{
		const RowHandle Row = CurrentPath[Index];
		if (!Storage->IsRowAssigned(Row))
		{
			continue;
		}

		const TArray<RowHandle> Path = BuildPathFromRoot(Row);
		const bool bIsNavigablePath = !Path.IsEmpty() && Algo::AllOf(MakeArrayView(Path).RightChop(1), [this](RowHandle PathRow)
		{
			return Storage->IsRowAssigned(PathRow) && IsNavigableRow(PathRow);
		});
		if (bIsNavigablePath)
		{
			if (Path != CurrentPath)
			{
				NavigateTo(Row);
			}
			return;
		}
	}

	if (CurrentPath.Num() > 1)
	{
		NavigateTo(RootLocation);
	}
}

void SNavigableContentView::NavigateTo(UE::Editor::DataStorage::RowHandle Row)
{
	CurrentPath = BuildPathFromRoot(Row);
	if (TableViewer)
	{
		UpdateShownRows();
		TableViewer->SetQueryStack(ShownRows);
	}
	SelectCurrentRowInTree();
	RebuildBreadcrumbs();
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::BuildPathFromRoot(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Path;
	for (RowHandle Current = Row;
		Current != InvalidRowHandle && Path.Num() < TedsContentBrowser::Private::MaxPathDepth;
		Current = Storage->GetRelationObject(Hierarchy->NavigationHierarchy, Current))
	{
		Path.Add(Current);
		if (Current == RootLocation)
		{
			Algo::Reverse(Path);
			return Path;
		}
	}
	return {};
}

bool SNavigableContentView::IsNavigableRow(UE::Editor::DataStorage::RowHandle Row) const
{
	return Hierarchy.IsSet() && Storage->MatchesColumns(Row, Hierarchy->NavigableConditions);
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::GetChildRows(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Children;
	if (Storage->IsRowAssigned(Row))
	{
		Storage->GetRelationSubjects(Hierarchy->NavigationHierarchy, Row, Children);
	}
	return Children;
}

bool SNavigableContentView::HasNavigableChildRows(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	for (const RowHandle Child : GetChildRows(Row))
	{
		if (IsNavigableRow(Child))
		{
			return true;
		}
	}
	return false;
}

bool SNavigableContentView::CanNavigateUp() const
{
	return CurrentPath.Num() > 1;
}

FReply SNavigableContentView::OnNavigateUpClicked()
{
	if (CanNavigateUp())
	{
		NavigateTo(CurrentPath[CurrentPath.Num() - 2]);
	}
	return FReply::Handled();
}

void SNavigableContentView::OnBreadcrumbClicked(const UE::Editor::DataStorage::RowHandle& Row)
{
	NavigateTo(Row);
}

bool SNavigableContentView::CrumbHasNavigableChildRows(const UE::Editor::DataStorage::RowHandle& Row) const
{
	return HasNavigableChildRows(Row);
}

TSharedRef<SWidget> SNavigableContentView::MakeCrumbMenu(const UE::Editor::DataStorage::RowHandle& Row)
{
	using namespace UE::Editor::DataStorage;
	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	for (const RowHandle Child : GetChildRows(Row))
	{
		if (!IsNavigableRow(Child))
		{
			continue;
		}
		MenuBuilder.AddMenuEntry(
			FText::FromString(GetItemName(Child)),
			FText::GetEmpty(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.FolderClosed")),
			FUIAction(FExecuteAction::CreateSP(this, &SNavigableContentView::NavigateTo, Child)));
	}
	return MenuBuilder.MakeWidget();
}

void SNavigableContentView::RebuildBreadcrumbs()
{
	using namespace UE::Editor::DataStorage;
	if (!BreadcrumbTrail.IsValid())
	{
		return;
	}

	BreadcrumbTrail->ClearCrumbs();
	for (const RowHandle Row : CurrentPath)
	{
		BreadcrumbTrail->PushCrumb(TAttribute<FText>::CreateSP(this, &SNavigableContentView::GetCrumbLabel, Row), Row);
	}
}

FText SNavigableContentView::GetCrumbLabel(UE::Editor::DataStorage::RowHandle Row) const
{
	// The root shows as the All folder of SPathView
	return Row == RootLocation ? LOCTEXT("RootBreadcrumb", "All") : FText::FromString(GetItemName(Row));
}

void SNavigableContentView::OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo)
{
	if (bSuppressTreeSelectionNavigation || Row == UE::Editor::DataStorage::InvalidRowHandle)
	{
		return;
	}
	NavigateTo(Row);
}

void SNavigableContentView::SelectCurrentRowInTree()
{
	if (!NavigationTree.IsValid() || CurrentPath.Num() == 0)
	{
		return;
	}

	TGuardValue<bool> SelectionGuard(bSuppressTreeSelectionNavigation, true);

	// RootLocation is not in the tree, so it is never expanded or selected
	if (CurrentPath.Last() == RootLocation)
	{
		NavigationTree->ClearSelection();
		return;
	}

	if (CurrentPath.Num() > 2)
	{
		NavigationTree->ExpandWithParents(CurrentPath[CurrentPath.Num() - 2]);
	}
	NavigationTree->SetSelection(CurrentPath.Last(), true, ESelectInfo::Direct);
	NavigationTree->ScrollIntoView(CurrentPath.Last());
}

EVisibility SNavigableContentView::GetHierarchyViewVisibility() const
{
	return Storage->IsRowAssigned(RootLocation) ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
