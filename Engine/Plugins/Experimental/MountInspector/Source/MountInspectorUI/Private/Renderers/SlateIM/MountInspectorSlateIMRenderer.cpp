// Copyright Epic Games, Inc. All Rights Reserved.

#include "Renderers/SlateIM/MountInspectorSlateIMRenderer.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Misc/StringBuilder.h"
#include "MountInspectorTypes.h"
#include "SlateIM.h"
#include "Styling/SlateColor.h"
#include "ViewModel/MountInspectorViewModel.h"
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

static void DrawFileState(const TOptional<FMountInspectorFileEntry>& File)
{
	if (!File.IsSet())
	{
		SlateIM::Text(TEXTVIEW("-"), FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f)));
		return;
	}

	SlateIM::Text(LexToString(File->State), GetStateColor(File->State));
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

	for (const TPair<FString, FString>& Detail : File->Details)
	{
		OutDescription.Appendf(TEXT(" %s=%s"), *Detail.Key, *Detail.Value);
	}
}

} // namespace UE::MountInspector::Private

FMountInspectorSlateIMRenderer::FMountInspectorSlateIMRenderer()
	: BackgroundBrush(FLinearColor(0.02f, 0.02f, 0.02f, 1.0f))
{
	for (uint8 FilterIndex = 0; FilterIndex < static_cast<uint8>(EMountInspectorStateFilter::Num); ++FilterIndex)
	{
		StateFilterItems.Add(LexToString(static_cast<EMountInspectorStateFilter>(FilterIndex)));
	}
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

	DrawToolbar();
	DrawContainerTable();
	DrawOptions();
	DrawDetails();

	SlateIM::EndVerticalStack();
	SlateIM::EndBorder();
}

void FMountInspectorSlateIMRenderer::DrawToolbar()
{
	SlateIM::BeginHorizontalStack();

	SlateIM::VAlign(VAlign_Center);
	SlateIM::Text(TEXTVIEW("MountInspector"));

	FString FilterText = ViewModel->GetFilterText();
	SlateIM::MinWidth(240.0f);
	if (SlateIM::EditableText(FilterText, {.HintText = TEXTVIEW("Filter by name")}))
	{
		ViewModel->SetFilterText(FilterText);
	}

	int32 StateFilterIndex = static_cast<int32>(ViewModel->GetStateFilter());
	if (SlateIM::ComboBox(StateFilterItems, StateFilterIndex))
	{
		ViewModel->SetStateFilter(static_cast<EMountInspectorStateFilter>(StateFilterIndex));
	}

	if (SlateIM::Button(TEXTVIEW("Refresh")))
	{
		ViewModel->HandleAction(EMountInspectorAction::Refresh);
	}

	if (SlateIM::Button(TEXTVIEW("Options")))
	{
		ViewModel->HandleAction(EMountInspectorAction::OpenOptions);
	}

	const FMountInspectorSummary& Summary = ViewModel->GetSummary();
	SlateIM::VAlign(VAlign_Center);
	SlateIM::Text(FString::Printf(TEXT("%d of %d containers - %d mounted - %d problems"),
		Summary.NumShown, Summary.NumContainers, Summary.NumMounted, Summary.NumProblems));

	SlateIM::EndHorizontalStack();
}

void FMountInspectorSlateIMRenderer::DrawContainerTable()
{
	const bool bScrollToSelection = ViewModel->ConsumeScrollSelectionIntoView();
	const FMountInspectorSnapshot& Snapshot = ViewModel->GetSnapshot();

	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::BeginTable({.SelectionMode = ESelectionMode::Single});

	SlateIM::InitialTableColumnWidth(UE::MountInspector::Private::ContainerColumnWidth);
	SlateIM::AddTableColumn("Container", {.Label = TEXTVIEW("Container")});
	for (const EMountInspectorFileType FileType : UE::MountInspector::Private::ColumnFileTypes)
	{
		SlateIM::InitialTableColumnWidth(120.0f);
		SlateIM::AddTableColumn(FName(LexToString(FileType)), {.Label = LexToString(FileType)});
	}
	SlateIM::InitialTableColumnWidth(60.0f);
	SlateIM::AddTableColumn("Order", {.Label = TEXTVIEW("Order")});
	SlateIM::AddTableColumn("Directory", {.Label = TEXTVIEW("Directory")});

	const TConstArrayView<FMountInspectorRow> Rows = ViewModel->GetRows();
	if (Rows.IsEmpty())
	{
		// SlateIM only discards the previous frame's rows when the body begins, and NextTableCell is what normally begins it.
		SlateIM::BeginTableBody();
		SlateIM::EndTableBody();
	}

	for (int32 RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
	{
		const FMountInspectorContainer& Container = Snapshot.Containers[Rows[RowIndex].DataIndex];

		// The view model owns the selection. SlateIM is told what it is, and reports clicks through bPressed.
		bool bSelected = RowIndex == ViewModel->GetSelectedRow();
		bool bPressed = false;
		const bool bContentsRequired = SlateIM::NextTableCell(&bSelected, &bPressed);

		// Rows far from the visible part don't need their contents, and those are the ones that need to be scrolled to.
		// The row exists either way, so the scroll request is made whether or not the contents are required.
		if (RowIndex == ViewModel->GetSelectedRow() && bScrollToSelection)
		{
			SlateIM::ScrollTableRowIntoView();
		}

		if (bContentsRequired)
		{
			// SlateIM text wraps, and without a minimum width the cell collapses and wraps names that fit the column.
			SlateIM::MinWidth(UE::MountInspector::Private::ContainerColumnWidth);
			SlateIM::Text(Container.Name);
		}

		if (bPressed)
		{
			ViewModel->SelectRow(RowIndex);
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
			SlateIM::Text(Order != INDEX_NONE ? LexToString(Order) : FString(TEXT("-")));
		}

		if (SlateIM::NextTableCell())
		{
			SlateIM::Text(ViewModel->GetRowDirectory(RowIndex));
		}
	}

	SlateIM::EndTable();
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
	const FMountInspectorContainer* Container = ViewModel->GetSelectedContainer();

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::MinWidth(UE::MountInspector::Private::ContainerColumnWidth);
	SlateIM::Text(Container != nullptr ? FStringView(Container->Name) : TEXTVIEW("No container selected"));

	// One line per file type, always emitted, so the call sequence is the same whatever is selected.
	TStringBuilder<512> Line;
	for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
	{
		Line.Reset();
		if (Container != nullptr)
		{
			UE::MountInspector::Private::DescribeFile(*Container, static_cast<EMountInspectorFileType>(FileTypeIndex), Line);
		}

		SlateIM::AutoSize();
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Text(Line.ToView());
	}

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Text(TEXTVIEW("F5 / Y: refresh    F2 / X: state filter    View: options    Up / Down: select    Esc / B: close"));
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
