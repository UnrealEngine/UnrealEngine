// Copyright Epic Games, Inc. All Rights Reserved.

#include "Renderers/SlateIM/MountInspectorSlateIMRenderer.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Algo/Compare.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Misc/StringBuilder.h"
#include "MountInspectorTypes.h"
#include "SlateIM.h"
#include "Styling/SlateColor.h"
#include "ViewModel/MountInspectorViewModel.h"
#include "ViewModel/MountInspectorViewModelTypes.h"
#include "Widgets/SWidget.h"

namespace UE::MountInspector::Private
{

static const FName RootName("MountInspector");

/** The file types that get a column, in column order. */
static constexpr EMountInspectorFileType ColumnFileTypes[] =
{
	EMountInspectorFileType::Pak,
	EMountInspectorFileType::Utoc,
	EMountInspectorFileType::OnDemandToc,
	EMountInspectorFileType::EditorOptionalUtoc,
};

/** Wide enough for the longest container names, such as pakchunk100ondemand-epic-WindowsClient. */
constexpr float ContainerColumnWidth = 460.0f;

/**
 * Column widths. SlateIM text always wraps, and a table cell can be laid out narrower than its column, so every cell sets
 * its column width as a minimum. SlateIM only applies a column width when the column is created, and has no fit-to-content.
 */
constexpr float FileStateColumnWidth = 120.0f;
constexpr float OrderColumnWidth = 60.0f;
/** Wide enough for one long bundle name, such as FortniteBRHighOptionalInstall. */
constexpr float BundleColumnWidth = 260.0f;
/** Wide enough for a container's files under a bundle, such as "pak Mounted, utoc Mounted, uondemandtoc Mounted". */
constexpr float BundleStateColumnWidth = 380.0f;
constexpr float FlagColumnWidth = 80.0f;
constexpr float ProgressColumnWidth = 120.0f;
/** The last column fills the rest of the table. This only stops short text wrapping in it. */
constexpr float FilesColumnMinWidth = 320.0f;

/**
 * The toolbar summary text wraps for the same reason, and holds up to
 * "152 of 152 containers - 97 mounted - 3 problems - 12 bundle warnings - matching files to bundles...".
 */
constexpr float SummaryMinWidth = 640.0f;

/** Name of the Install Bundles tab row that groups the containers with files no bundle owns. */
constexpr FStringView UnbundledGroupName = TEXTVIEW("(Not in any bundle)");

/** How far containers are indented under their bundle on the Bundles tab. Also the room left for the expand button. */
constexpr float TreeIndentWidth = 32.0f;

static FSlateColor GetStateColor(EMountInspectorEntryState State)
{
	switch (State)
	{
	case EMountInspectorEntryState::Mounted:
		return FSlateColor(FLinearColor(0.3f, 0.9f, 0.4f));
	case EMountInspectorEntryState::Unmounted:
		return FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f));
	case EMountInspectorEntryState::Missing:
		return FSlateColor(FLinearColor(1.0f, 0.6f, 0.2f));
	case EMountInspectorEntryState::PendingEncryptionKey:
	case EMountInspectorEntryState::PendingHostGroup:
		return FSlateColor(FLinearColor(1.0f, 0.9f, 0.3f));
	default:
		return FSlateColor(FLinearColor(1.0f, 0.3f, 0.3f));
	}
}

/**
 * Draws the text of a table cell. Filling the cell makes the text wrap at the column width, so it re-wraps when the column is
 * resized. Left aligned, it would only get its own desired width and stay wrapped at whatever width it was first laid out at.
 * MinWidth stops the first layout pass, before the column has a width, from wrapping text that fits.
 */
static void DrawCellText(FStringView Text, float MinWidth, FSlateColor Color = FSlateColor::UseForeground())
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::MinWidth(MinWidth);
	SlateIM::Text(Text, Color);
}

static void DrawFileState(const TOptional<FMountInspectorFileEntry>& File)
{
	if (!File.IsSet())
	{
		DrawCellText(TEXTVIEW("-"), FileStateColumnWidth, FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f)));
		return;
	}

	DrawCellText(LexToString(File->State), FileStateColumnWidth, GetStateColor(File->State));
}

/** Appends a one line description of a file to OutDescription, or nothing if the container has no such file. */
static void DescribeFile(const FMountInspectorContainer& Container, EMountInspectorFileType FileType, FStringBuilderBase& OutDescription)
{
	const TOptional<FMountInspectorFileEntry>& File = Container.GetFile(FileType);
	if (!File.IsSet())
	{
		return;
	}

	OutDescription.Appendf(TEXT("%s: %s [%s]"), LexToString(FileType), *File->Path, LexToString(File->State));
	if (File->Order != INDEX_NONE)
	{
		OutDescription.Appendf(TEXT(" order=%d"), File->Order);
	}

	if (!File->MountId.IsEmpty())
	{
		OutDescription.Appendf(TEXT(" mountId=%s"), *File->MountId);
	}

	if (!File->OwningBundle.IsNone())
	{
		OutDescription << TEXT(" bundle=") << File->OwningBundle;
	}

	if (!File->SubsetExcludedBundle.IsNone())
	{
		OutDescription << TEXT(" excludedBySubsetOf=") << File->SubsetExcludedBundle;
	}

	for (const TPair<FString, FString>& Detail : File->Details)
	{
		OutDescription.Appendf(TEXT(" %s=%s"), *Detail.Key, *Detail.Value);
	}
}

/** Appends a one line description of the container's .ucas and .sig files, or nothing if it has none. */
static void DescribeCompanionFiles(const FMountInspectorContainer& Container, FStringBuilderBase& OutDescription)
{
	for (const FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
	{
		OutDescription << (OutDescription.Len() > 0 ? TEXT("    ") : TEXT("companions: ")) << CompanionFile.Path;
		if (!CompanionFile.OwningBundle.IsNone())
		{
			OutDescription << TEXT(" bundle=") << CompanionFile.OwningBundle;
		}

		if (!CompanionFile.SubsetExcludedBundle.IsNone())
		{
			OutDescription << TEXT(" excludedBySubsetOf=") << CompanionFile.SubsetExcludedBundle;
		}
	}
}

static FSlateColor GetWarningColor()
{
	return FSlateColor(FLinearColor(1.0f, 0.6f, 0.2f));
}

/** The distinct owning bundles of the container's files, comma separated, or "-" if none. */
static void DescribeOwningBundles(const FMountInspectorContainer& Container, FStringBuilderBase& OutDescription)
{
	TArray<FName, TInlineAllocator<2>> OwningBundles;
	for (const TOptional<FMountInspectorFileEntry>& File : Container.Files)
	{
		if (File.IsSet() && !File->OwningBundle.IsNone())
		{
			OwningBundles.AddUnique(File->OwningBundle);
		}
	}

	if (OwningBundles.IsEmpty())
	{
		OutDescription << TEXT('-');
		return;
	}

	for (int32 BundleIndex = 0; BundleIndex < OwningBundles.Num(); ++BundleIndex)
	{
		if (BundleIndex > 0)
		{
			OutDescription << TEXT(", ");
		}
		OutDescription << OwningBundles[BundleIndex];
	}
}

static FSlateColor GetBundleStateColor(EMountInspectorBundleState State)
{
	switch (State)
	{
	case EMountInspectorBundleState::UpToDate:
		return FSlateColor(FLinearColor(0.3f, 0.9f, 0.4f));
	case EMountInspectorBundleState::NeedsUpdate:
		return FSlateColor(FLinearColor(1.0f, 0.9f, 0.3f));
	case EMountInspectorBundleState::NotInstalled:
		return FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f));
	default:
		return FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
	}
}

static void DescribeBundle(const FMountInspectorBundle& Bundle, FStringBuilderBase& OutDescription)
{
	OutDescription.Appendf(TEXT("state=%s mounted=%s ondemand=%s"),
		LexToString(Bundle.State),
		Bundle.bMounted ? TEXT("true") : TEXT("false"),
		Bundle.bIoStoreOnDemand ? TEXT("true") : TEXT("false"));
	if (Bundle.Progress.IsSet())
	{
		OutDescription.Appendf(TEXT(" progress=%.0f%%"), *Bundle.Progress * 100.0f);
	}
}

} // namespace UE::MountInspector::Private

FMountInspectorSlateIMRenderer::FMountInspectorSlateIMRenderer()
	: BackgroundBrush(FLinearColor(0.02f, 0.02f, 0.02f, 1.0f))
{
}

TSharedPtr<SWidget> FMountInspectorSlateIMRenderer::CreateRootWidget(const TSharedRef<FMountInspectorViewModel>& InViewModel)
{
	ViewModel = InViewModel;

	// SlateIM only creates the widget on the first Begin call, so the root is drawn once here to get it.
	const bool bRootValid = SlateIM::BeginExposedRoot(UE::MountInspector::Private::RootName, RootWidget);
	if (bRootValid)
	{
		DrawPanel();
	}
	SlateIM::EndRoot();

	return RootWidget;
}

bool FMountInspectorSlateIMRenderer::Tick()
{
	TSharedPtr<SWidget> ExposedWidget;
	const bool bRootValid = SlateIM::BeginExposedRoot(UE::MountInspector::Private::RootName, ExposedWidget);
	if (bRootValid)
	{
		DrawPanel();
	}
	SlateIM::EndRoot();

	// SlateIM drops a root that wasn't updated for a frame and hands out a new widget the next time. The viewport still
	// holds the old one, which would stop updating, so this tells the host to close the panel.
	return !bRootValid || ExposedWidget == RootWidget;
}

void FMountInspectorSlateIMRenderer::DestroyRootWidget()
{
	RootWidget.Reset();
	ViewModel.Reset();
}

void FMountInspectorSlateIMRenderer::DrawPanel()
{
	// Mouse events must reach the viewport underneath, or the position it caches goes stale and debug overlays that
	// test for hover (such as the IAX HUD) stop working. Gameplay input is already blocked by the UI-only input mode.
	SlateIM::BeginBorder(&BackgroundBrush, EOrientation::Orient_Vertical, /*bAbsorbMouse*/ false, FMargin(16.0f));
	SlateIM::BeginVerticalStack(/*bMaximizeContent*/ true);

	DrawTabs();
	DrawToolbar();
	if (ViewModel->GetActiveTab() == EMountInspectorTab::Bundles)
	{
		// SlateIM matches widgets by call position and keeps a table's columns, widths included, for as long as the table
		// widget lives. The extra stack gives the bundle table its own widget instead of reusing the container table's.
		SlateIM::Fill();
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::VAlign(VAlign_Fill);
		SlateIM::BeginVerticalStack(/*bMaximizeContent*/ true);
		DrawBundleTable();
		SlateIM::EndVerticalStack();
	}
	else
	{
		DrawContainerTable();
	}
	DrawOptions();
	DrawDetails();

	SlateIM::EndVerticalStack();
	SlateIM::EndBorder();
}

void FMountInspectorSlateIMRenderer::DrawTabs()
{
	SlateIM::AutoSize();
	SlateIM::BeginHorizontalStack();

	// The Bundles tab is last, so the widgets before it keep their place when it comes and goes.
	for (uint8 TabIndex = 0; TabIndex < static_cast<uint8>(EMountInspectorTab::Num); ++TabIndex)
	{
		const EMountInspectorTab Tab = static_cast<EMountInspectorTab>(TabIndex);
		if (!ViewModel->IsTabAvailable(Tab))
		{
			continue;
		}

		// SlateIM has no toggle button, so the active tab is shown as a disabled button.
		if (SlateIM::Button(LexToString(Tab), /*bEnabled*/ Tab != ViewModel->GetActiveTab()))
		{
			ViewModel->SetActiveTab(Tab);
		}
	}

	SlateIM::EndHorizontalStack();
}

void FMountInspectorSlateIMRenderer::DrawToolbar()
{
	SlateIM::BeginHorizontalStack();

	SlateIM::VAlign(VAlign_Center);
	SlateIM::Text(TEXTVIEW("MountInspector"));

	FMountInspectorListViewModel& ActiveView = ViewModel->GetActiveView();

	FString FilterText = ActiveView.GetFilterText();
	SlateIM::MinWidth(240.0f);
	if (SlateIM::EditableText(FilterText, {.HintText = TEXTVIEW("Filter by name")}))
	{
		ActiveView.SetFilterText(FilterText);
	}

	TArray<EMountInspectorStateFilter, TInlineAllocator<static_cast<uint8>(EMountInspectorStateFilter::Num)>> AvailableStateFilters;
	for (uint8 FilterIndex = 0; FilterIndex < static_cast<uint8>(EMountInspectorStateFilter::Num); ++FilterIndex)
	{
		const EMountInspectorStateFilter Filter = static_cast<EMountInspectorStateFilter>(FilterIndex);
		if (UE::MountInspector::Private::IsStateFilterAvailable(ViewModel->GetSnapshot(), Filter))
		{
			AvailableStateFilters.Add(Filter);
		}
	}

	// SlateIM keeps the combo box items it was first given unless told to refresh them.
	const bool bStateFiltersChanged = !Algo::Compare(StateFilters, AvailableStateFilters);
	if (bStateFiltersChanged)
	{
		StateFilters = AvailableStateFilters;
		StateFilterItems.Reset(StateFilters.Num());
		for (const EMountInspectorStateFilter Filter : StateFilters)
		{
			StateFilterItems.Add(LexToString(Filter));
		}
	}

	int32 StateFilterIndex = StateFilters.IndexOfByKey(ActiveView.GetStateFilter());
	if (SlateIM::ComboBox(StateFilterItems, StateFilterIndex, {.bForceRefresh = bStateFiltersChanged}) && StateFilters.IsValidIndex(StateFilterIndex))
	{
		ActiveView.SetStateFilter(StateFilters[StateFilterIndex]);
	}

	if (SlateIM::Button(TEXTVIEW("Refresh")))
	{
		ViewModel->HandleAction(EMountInspectorAction::Refresh);
	}

	if (SlateIM::Button(TEXTVIEW("Options")))
	{
		ViewModel->HandleAction(EMountInspectorAction::OpenOptions);
	}

	const TCHAR* PendingText = ViewModel->GetSnapshot().BundleOwnership == EMountInspectorBundleOwnership::Matching ? TEXT(" - matching files to bundles...") : TEXT("");
	if (ViewModel->GetActiveTab() == EMountInspectorTab::Bundles)
	{
		FMountInspectorBundlesViewModel& BundlesView = ViewModel->GetBundlesView();
		if (SlateIM::Button(TEXTVIEW("Expand all")))
		{
			BundlesView.SetAllExpanded(true);
		}

		if (SlateIM::Button(TEXTVIEW("Collapse all")))
		{
			BundlesView.SetAllExpanded(false);
		}

		bool bShowEmptyBundles = BundlesView.GetShowEmptyBundles();
		SlateIM::VAlign(VAlign_Center);
		if (SlateIM::CheckBox(bShowEmptyBundles, {.Label = TEXTVIEW("Show empty bundles")}))
		{
			BundlesView.SetShowEmptyBundles(bShowEmptyBundles);
		}

		const bool bCanShowInContainers = BundlesView.GetSelectedContainer() != nullptr || BundlesView.IsUnbundledGroupSelected();
		if (SlateIM::Button(TEXTVIEW("Show in Containers"), bCanShowInContainers))
		{
			ViewModel->ShowSelectionInContainers();
		}

		const FMountInspectorBundlesSummary& Summary = BundlesView.GetSummary();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(UE::MountInspector::Private::SummaryMinWidth);
		SlateIM::Text(FString::Printf(TEXT("%d of %d bundles - %d mounted%s"),
			Summary.NumShown, Summary.NumBundles, Summary.NumMounted, PendingText));
	}
	else
	{
		const FMountInspectorContainersViewModel& ContainersView = ViewModel->GetContainersView();
		const bool bBundlesInUse = ViewModel->GetSnapshot().AreBundlesInUse();

		const FMountInspectorContainersSummary& Summary = ContainersView.GetSummary();
		TStringBuilder<128> SummaryText;
		SummaryText.Appendf(TEXT("%d of %d containers - %d mounted - %d problems"), Summary.NumShown, Summary.NumContainers, Summary.NumMounted, Summary.NumProblems);
		if (bBundlesInUse)
		{
			SummaryText.Appendf(TEXT(" - %d bundle warnings"), Summary.NumBundleWarnings);
		}
		SummaryText << PendingText;

		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(UE::MountInspector::Private::SummaryMinWidth);
		SlateIM::Text(SummaryText.ToView());
	}

	SlateIM::EndHorizontalStack();
}

void FMountInspectorSlateIMRenderer::DrawContainerTable()
{
	FMountInspectorContainersViewModel& ContainersView = ViewModel->GetContainersView();
	const bool bScrollToSelection = ContainersView.ConsumeScrollSelectionIntoView();
	const FMountInspectorSnapshot& Snapshot = ViewModel->GetSnapshot();

	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::BeginTable({.SelectionMode = ESelectionMode::Single});

	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::ContainerColumnWidth);
	SlateIM::AddTableColumn("Container", {.Label = TEXTVIEW("Container")});
	for (const EMountInspectorFileType FileType : UE::MountInspector::Private::ColumnFileTypes)
	{
		SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::FileStateColumnWidth);
		SlateIM::AddTableColumn(FName(LexToString(FileType)), {.Label = LexToString(FileType)});
	}
	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::OrderColumnWidth);
	SlateIM::AddTableColumn("Order", {.Label = TEXTVIEW("Order")});

	// Changes the column set when the bundle manager appears, goes away, or turns out to have no bundles.
	const bool bShowBundles = Snapshot.AreBundlesInUse();
	if (bShowBundles)
	{
		SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::BundleColumnWidth);
		SlateIM::AddTableColumn("Bundle", {.Label = TEXTVIEW("Bundle(s)")});
	}
	SlateIM::AddTableColumn("Directory", {.Label = TEXTVIEW("Directory")});

	const TConstArrayView<FMountInspectorContainerRow> Rows = ContainersView.GetRows();
	if (Rows.IsEmpty())
	{
		// SlateIM only discards the previous frame's rows when the body begins, and NextTableCell is what normally begins it.
		SlateIM::BeginTableBody();
		SlateIM::EndTableBody();
	}

	const int32 SelectedRow = ContainersView.GetSelectedRow();
	for (int32 RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
	{
		const FMountInspectorContainerRow& Row = Rows[RowIndex];
		const FMountInspectorContainer& Container = Snapshot.Containers[Row.ContainerIndex];

		// The view model owns the selection. SlateIM is told what it is, and reports clicks through bPressed.
		bool bSelected = RowIndex == SelectedRow;
		bool bPressed = false;
		const bool bContentsRequired = SlateIM::NextTableCell(&bSelected, &bPressed);

		// Rows far from the visible part don't need their contents, and those are the ones that need to be scrolled to.
		// The row exists either way, so the scroll request is made whether or not the contents are required.
		if (RowIndex == SelectedRow && bScrollToSelection)
		{
			SlateIM::ScrollTableRowIntoView();
		}

		if (bContentsRequired)
		{
			// SlateIM text wraps, and without a minimum width the cell collapses and wraps names that fit the column.
			UE::MountInspector::Private::DrawCellText(Container.Name, UE::MountInspector::Private::ContainerColumnWidth);
		}

		if (bPressed)
		{
			ContainersView.SelectRow(RowIndex);
		}

		for (const EMountInspectorFileType FileType : UE::MountInspector::Private::ColumnFileTypes)
		{
			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawFileState(Container.GetFile(FileType));
			}
		}

		if (SlateIM::NextTableCell())
		{
			const int32 Order = Container.GetOrder();
			UE::MountInspector::Private::DrawCellText(Order != INDEX_NONE ? LexToString(Order) : FString(TEXT("-")), UE::MountInspector::Private::OrderColumnWidth);
		}

		if (bShowBundles && SlateIM::NextTableCell())
		{
			TStringBuilder<256> OwningBundles;
			UE::MountInspector::Private::DescribeOwningBundles(Container, OwningBundles);
			const bool bHasWarnings = Container.BundleWarnings != EMountInspectorBundleWarnings::None;
			if (bHasWarnings)
			{
				OwningBundles << TEXT(" [");
				AppendBundleWarnings(Container.BundleWarnings, OwningBundles);
				OwningBundles << TEXT(']');
			}
			UE::MountInspector::Private::DrawCellText(OwningBundles.ToView(), UE::MountInspector::Private::BundleColumnWidth,
				bHasWarnings ? UE::MountInspector::Private::GetWarningColor() : FSlateColor::UseForeground());
		}

		if (SlateIM::NextTableCell())
		{
			UE::MountInspector::Private::DrawCellText(Row.Directory, UE::MountInspector::Private::FilesColumnMinWidth);
		}
	}

	SlateIM::EndTable();
}

void FMountInspectorSlateIMRenderer::DrawBundleTable()
{
	FMountInspectorBundlesViewModel& BundlesView = ViewModel->GetBundlesView();
	const bool bScrollToSelection = BundlesView.ConsumeScrollSelectionIntoView();
	const FMountInspectorSnapshot& Snapshot = ViewModel->GetSnapshot();

	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::BeginTable({.SelectionMode = ESelectionMode::Single});

	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::ContainerColumnWidth);
	SlateIM::AddTableColumn("BundleName", {.Label = TEXTVIEW("Bundle / container")});
	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::BundleStateColumnWidth);
	SlateIM::AddTableColumn("BundleState", {.Label = TEXTVIEW("State")});
	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::FlagColumnWidth);
	SlateIM::AddTableColumn("BundleMounted", {.Label = TEXTVIEW("Mounted")});
	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::FlagColumnWidth);
	SlateIM::AddTableColumn("BundleOnDemand", {.Label = TEXTVIEW("OnDemand")});
	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::ProgressColumnWidth);
	SlateIM::AddTableColumn("BundleProgress", {.Label = TEXTVIEW("Progress")});
	SlateIM::AddTableColumn("BundleFiles", {.Label = TEXTVIEW("Files / directory")});

	const TConstArrayView<FMountInspectorBundleRow> Rows = BundlesView.GetRows();
	if (Rows.IsEmpty())
	{
		SlateIM::BeginTableBody();
		SlateIM::EndTableBody();
	}

	const FSlateColor DimColor(FLinearColor(0.5f, 0.5f, 0.5f));
	TStringBuilder<256> Text;

	// Applied after the table is drawn, because toggling rebuilds the rows this loop is reading.
	int32 RowToToggle = INDEX_NONE;
	const int32 SelectedRow = BundlesView.GetSelectedRow();
	for (int32 RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
	{
		const FMountInspectorBundleRow& Row = Rows[RowIndex];
		const bool bHeaderRow = Row.Kind != EMountInspectorBundleRowKind::Container;

		bool bSelected = RowIndex == SelectedRow;
		bool bPressed = false;
		const bool bContentsRequired = SlateIM::NextTableCell(&bSelected, &bPressed);

		if (RowIndex == SelectedRow && bScrollToSelection)
		{
			SlateIM::ScrollTableRowIntoView();
		}

		// The view model flattens the tree, so the arrow and the indentation are drawn here rather than with SlateIM's own tree rows.
		if (bContentsRequired)
		{
			SlateIM::BeginHorizontalStack();
			if (bHeaderRow)
			{
				SlateIM::VAlign(VAlign_Center);
				if (SlateIM::Button(Row.bExpanded ? TEXTVIEW("v") : TEXTVIEW(">"), /*bEnabled*/ !Row.bExpansionForced))
				{
					RowToToggle = RowIndex;
				}

				SlateIM::VAlign(VAlign_Center);
				// Stack slots size to their content, so the name has to fill the rest of the row to follow the column width.
				SlateIM::Fill();
				Text.Reset();
				if (Row.Kind == EMountInspectorBundleRowKind::Bundle)
				{
					Text << Snapshot.Bundles[Row.BundleIndex].Name;
				}
				else
				{
					Text << UE::MountInspector::Private::UnbundledGroupName;
				}
				UE::MountInspector::Private::DrawCellText(Text.ToView(), UE::MountInspector::Private::ContainerColumnWidth - UE::MountInspector::Private::TreeIndentWidth);
			}
			else
			{
				SlateIM::Spacer(FVector2D(UE::MountInspector::Private::TreeIndentWidth, 0.0f));
				SlateIM::VAlign(VAlign_Center);
				SlateIM::Fill();
				UE::MountInspector::Private::DrawCellText(Snapshot.Containers[Row.ContainerIndex].Name, UE::MountInspector::Private::ContainerColumnWidth - UE::MountInspector::Private::TreeIndentWidth);
			}
			SlateIM::EndHorizontalStack();
		}

		if (bPressed)
		{
			BundlesView.SelectRow(RowIndex);
		}

		if (Row.Kind == EMountInspectorBundleRowKind::UnbundledGroup)
		{
			for (int32 EmptyCellIndex = 0; EmptyCellIndex < 4; ++EmptyCellIndex)
			{
				if (SlateIM::NextTableCell())
				{
					UE::MountInspector::Private::DrawCellText(TEXTVIEW("-"), UE::MountInspector::Private::FlagColumnWidth, DimColor);
				}
			}

			if (SlateIM::NextTableCell())
			{
				const bool bAnyMounted = BundlesView.GetSummary().NumUnbundledMounted > 0;
				UE::MountInspector::Private::DrawCellText(BundlesView.GetUnbundledGroupSummary(), UE::MountInspector::Private::FilesColumnMinWidth,
					bAnyMounted ? UE::MountInspector::Private::GetWarningColor() : FSlateColor::UseForeground());
			}
		}
		else if (Row.Kind == EMountInspectorBundleRowKind::Bundle)
		{
			const FMountInspectorBundle& Bundle = Snapshot.Bundles[Row.BundleIndex];

			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawCellText(LexToString(Bundle.State), UE::MountInspector::Private::BundleStateColumnWidth, UE::MountInspector::Private::GetBundleStateColor(Bundle.State));
			}

			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawCellText(Bundle.bMounted ? TEXTVIEW("Yes") : TEXTVIEW("No"), UE::MountInspector::Private::FlagColumnWidth);
			}

			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawCellText(Bundle.bIoStoreOnDemand ? TEXTVIEW("Yes") : TEXTVIEW("No"), UE::MountInspector::Private::FlagColumnWidth);
			}

			if (SlateIM::NextTableCell())
			{
				if (Bundle.Progress.IsSet())
				{
					SlateIM::HAlign(HAlign_Fill);
					SlateIM::MinWidth(UE::MountInspector::Private::ProgressColumnWidth);
					SlateIM::ProgressBar(Bundle.Progress);
				}
				else
				{
					UE::MountInspector::Private::DrawCellText(TEXTVIEW("-"), UE::MountInspector::Private::ProgressColumnWidth, DimColor);
				}
			}

			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawCellText(BundlesView.GetBundleSummary(Row.BundleIndex), UE::MountInspector::Private::FilesColumnMinWidth);
			}
		}
		else
		{
			const FMountInspectorContainer& Container = Snapshot.Containers[Row.ContainerIndex];

			// Only the files this bundle owns, or under the unbundled group, the files no bundle owns. The container's other files
			// can belong to another bundle.
			if (SlateIM::NextTableCell())
			{
				Text.Reset();
				for (const EMountInspectorFileType FileType : UE::MountInspector::Private::ColumnFileTypes)
				{
					const TOptional<FMountInspectorFileEntry>& File = Container.GetFile(FileType);
					if (Row.IsFileFromBundle(FileType) && File.IsSet())
					{
						Text.Appendf(TEXT("%s%s %s"), Text.Len() > 0 ? TEXT(", ") : TEXT(""), LexToString(FileType), LexToString(File->State));
					}
				}

				const bool bHasWarnings = Container.BundleWarnings != EMountInspectorBundleWarnings::None;
				if (bHasWarnings)
				{
					Text << TEXT(" [");
					AppendBundleWarnings(Container.BundleWarnings, Text);
					Text << TEXT(']');
				}
				UE::MountInspector::Private::DrawCellText(Text.ToView(), UE::MountInspector::Private::BundleStateColumnWidth,
					bHasWarnings ? UE::MountInspector::Private::GetWarningColor() : FSlateColor::UseForeground());
			}

			for (int32 EmptyCellIndex = 0; EmptyCellIndex < 3; ++EmptyCellIndex)
			{
				SlateIM::NextTableCell();
			}

			if (SlateIM::NextTableCell())
			{
				UE::MountInspector::Private::DrawCellText(Row.Directory, UE::MountInspector::Private::FilesColumnMinWidth, DimColor);
			}
		}
	}

	SlateIM::EndTable();

	if (RowToToggle != INDEX_NONE)
	{
		BundlesView.ToggleExpanded(RowToToggle);
	}
}

void FMountInspectorSlateIMRenderer::DrawOptions()
{
	// Below the table, so the table keeps its identity (and scroll position) whether the options are open or not.
	if (!ViewModel->IsOptionsOpen())
	{
		return;
	}

	SlateIM::AutoSize();
	SlateIM::Text(TEXTVIEW("Options    Up / Down: select    Enter / A: change    Esc / B: close"));

	const int32 SelectedOptionRow = ViewModel->GetSelectedOptionRow();
	for (uint8 OptionIndex = 0; OptionIndex < static_cast<uint8>(EMountInspectorOption::Num); ++OptionIndex)
	{
		const EMountInspectorOption Option = static_cast<EMountInspectorOption>(OptionIndex);

		SlateIM::AutoSize();
		SlateIM::BeginHorizontalStack();
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(SelectedOptionRow == OptionIndex ? TEXTVIEW(">") : TEXTVIEW(" "));

		bool bValue = ViewModel->GetOptionValue(Option);
		if (SlateIM::CheckBox(bValue, {.Label = LexToString(Option)}))
		{
			ViewModel->SetOptionValue(Option, bValue);
		}
		SlateIM::EndHorizontalStack();
	}

	SlateIM::AutoSize();
	SlateIM::BeginHorizontalStack();
	SlateIM::VAlign(VAlign_Center);
	SlateIM::Text(SelectedOptionRow == static_cast<int32>(EMountInspectorOption::Num) ? TEXTVIEW(">") : TEXTVIEW(" "));
	if (SlateIM::Button(TEXTVIEW("Reset to defaults")))
	{
		ViewModel->ResetOptions();
	}
	SlateIM::EndHorizontalStack();
}

void FMountInspectorSlateIMRenderer::DrawDetails()
{
	const bool bBundlesTab = ViewModel->GetActiveTab() == EMountInspectorTab::Bundles;
	const FMountInspectorContainer* Container = bBundlesTab ? ViewModel->GetBundlesView().GetSelectedContainer() : ViewModel->GetContainersView().GetSelectedContainer();
	const FMountInspectorBundle* Bundle = bBundlesTab ? ViewModel->GetBundlesView().GetSelectedBundle() : nullptr;
	const bool bUnbundledGroup = bBundlesTab && ViewModel->GetBundlesView().IsUnbundledGroupSelected();
	const bool bBundlesInUse = ViewModel->GetSnapshot().AreBundlesInUse();

	TStringBuilder<512> Line;
	if (Container != nullptr)
	{
		Line << Container->Name;
		if (Container->BundleWarnings != EMountInspectorBundleWarnings::None)
		{
			Line << TEXT("    bundle warnings: ");
			AppendBundleWarnings(Container->BundleWarnings, Line);
		}
	}
	else if (Bundle != nullptr)
	{
		Line << Bundle->Name;
	}
	else if (bUnbundledGroup)
	{
		Line << UE::MountInspector::Private::UnbundledGroupName;
	}
	else
	{
		Line << TEXT("Nothing selected");
	}

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::MinWidth(UE::MountInspector::Private::ContainerColumnWidth);
	SlateIM::Text(Line.ToView());

	// One line per file type and one for the companion files, always emitted, so the call sequence is the same whatever is
	// selected. A bundle or the unbundled group uses the first line.
	for (uint8 LineIndex = 0; LineIndex <= static_cast<uint8>(EMountInspectorFileType::Num); ++LineIndex)
	{
		Line.Reset();
		if (Container != nullptr)
		{
			if (LineIndex < static_cast<uint8>(EMountInspectorFileType::Num))
			{
				UE::MountInspector::Private::DescribeFile(*Container, static_cast<EMountInspectorFileType>(LineIndex), Line);
			}
			else if (bBundlesInUse)
			{
				// Companions are only kept for the bundle checks.
				UE::MountInspector::Private::DescribeCompanionFiles(*Container, Line);
			}
		}
		else if (Bundle != nullptr && LineIndex == 0)
		{
			UE::MountInspector::Private::DescribeBundle(*Bundle, Line);
		}
		else if (bUnbundledGroup && LineIndex == 0)
		{
			Line << TEXTVIEW("Files no bundle owns, because no FileRegex matches them or because a bundle's selected subset excludes them. Sources without FileRegex patterns, such as Valkyrie or platform chunks, can still deliver them.");
		}

		SlateIM::AutoSize();
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Text(Line.ToView());
	}

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Text(bBundlesInUse
		? TEXTVIEW("F5 / Y: refresh    F2 / X: state filter    Ctrl+Tab / RB, LB: tab    Left / Right: collapse, expand    Ctrl+Enter / R3: show in Containers    View: options    Up / Down: select    Esc / B: close")
		: TEXTVIEW("F5 / Y: refresh    F2 / X: state filter    View: options    Up / Down: select    Esc / B: close"));
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
