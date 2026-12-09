// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Renderers/SlateIM/MountInspectorSlateIMRenderer.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Algo/Compare.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "MountInspectorTypes.h"
#include "Rendering/SlateRenderer.h"
#include "SlateIM.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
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

/** Column widths of the details strip. Bundle names longer than the bundle column wrap. */
constexpr float DetailsTypeWidth = 110.0f;
constexpr float DetailsStateWidth = 150.0f;
/** The file name and provider details fill the rest of the row. */
constexpr float DetailsFillMinWidth = 480.0f;
/** The space between the file names and the provider details, which follow them on the same row. */
constexpr float DetailsInlineGap = 32.0f;
/** SlateIM's default slot padding, on each side. */
constexpr float DetailsSlotPadding = 3.0f;
/** The provider details wrap below this width. */
constexpr float DetailsInlineMinWidth = 200.0f;
/** The file name column is as wide as the widest file name of the container, up to this. Longer names wrap. */
constexpr float DetailsFileNameMaxWidth = 640.0f;
constexpr float DetailsOrderWidth = 60.0f;
/** Wide enough for the encrypted bundle names, such as Encrypted523697523E7C9F7A952DBA0E58B406F7. */
constexpr float DetailsBundleWidth = 340.0f;
constexpr float DetailsActionsWidth = 200.0f;
constexpr float DetailsFieldLabelWidth = 140.0f;
constexpr float DetailsFieldValueWidth = 260.0f;
constexpr float DetailsProgressBarWidth = 160.0f;

/**
 * The strip has a fixed height, whatever is selected, and scrolls what doesn't fit. If it followed its content, the table above
 * would resize as the selection moves and could hide the row that was just scrolled into view. This fits a container with
 * every file type, its details lines and a few companions.
 */
constexpr float DetailsHeight = 360.0f;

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

static FSlateColor GetWarningColor()
{
	return FSlateColor(FLinearColor(1.0f, 0.6f, 0.2f));
}

static FSlateColor GetDimColor()
{
	return FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
}

/**
 * The normal text style at another size. Only the size changes, because a cooked game may only have the glyphs of the default
 * typeface: text in the bold face drew nothing if it used a character outside that set.
 */
static FTextBlockStyle MakeDetailsTextStyle(float Size)
{
	const FTextBlockStyle& NormalText = FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
	FSlateFontInfo Font = NormalText.Font;
	Font.Size = Size;
	return FTextBlockStyle(NormalText).SetFont(Font);
}

static FStringView GetDetailsFileName(const FString& Path, bool bFullPaths)
{
	return bFullPaths ? FStringView(Path) : FPathViews::GetCleanFilename(Path);
}

/**
 * The width of the file name column when a file of the container has provider details, so the details of every row start at
 * the same place. 0 if no file has details, and the file names fill the row. PaintScale is the scale the panel is drawn at.
 * Glyph advances round at the drawn size, so text measured at scale 1 can be a pixel narrower than drawn, and wrap or clip.
 */
static float GetDetailsFileNameWidth(const FMountInspectorContainer& Container, bool bFullPaths, float PaintScale)
{
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateFontInfo& Font = FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText").Font;

	bool bAnyDetails = false;
	float Width = 0.0f;
	for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
	{
		const TOptional<FMountInspectorFileEntry>& File = Container.GetFile(static_cast<EMountInspectorFileType>(FileTypeIndex));
		if (File.IsSet())
		{
			bAnyDetails |= !File->MountId.IsEmpty() || !File->Details.IsEmpty();
			const float NameWidth = static_cast<float>(FontMeasure->Measure(GetDetailsFileName(File->Path, bFullPaths), Font, PaintScale).X) / PaintScale;
			Width = FMath::Max(Width, NameWidth);
		}
	}

	if (!bAnyDetails)
	{
		return 0.0f;
	}

	// Rounded up, so a name measured at a fraction of a pixel more than the column doesn't wrap.
	return FMath::Min(FMath::CeilToFloat(Width) + 1.0f, DetailsFileNameMaxWidth);
}

/** The selected item's name in the details strip header. */
static const FTextBlockStyle* GetDetailsHeaderStyle()
{
	static const FTextBlockStyle Style = MakeDetailsTextStyle(12.0f);
	return &Style;
}

/** Column and section labels in the details strip. */
static const FTextBlockStyle* GetDetailsLabelStyle()
{
	static const FTextBlockStyle Style = MakeDetailsTextStyle(8.0f);
	return &Style;
}

/** Draws a cell of the details strip. A width of 0 fills the rest of the row. Fixed widths keep the columns lined up between rows. */
static void DrawDetailsCell(FStringView Text, float Width, FSlateColor Color = FSlateColor::UseForeground(), const FTextBlockStyle* Style = nullptr)
{
	if (Width > 0.0f)
	{
		SlateIM::MinWidth(Width);
		SlateIM::MaxWidth(Width);
	}
	else
	{
		// Without a minimum, the first layout pass gives the text no width and it stays wrapped at that width.
		SlateIM::Fill();
		SlateIM::MinWidth(DetailsFillMinWidth);
	}
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Text(Text, Color, Style);
}

static void DrawDetailsSeparator()
{
	static const FSlateColorBrush SeparatorBrush(FLinearColor(0.07f, 0.07f, 0.07f, 1.0f));

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::BeginBorder(&SeparatorBrush, {.bAbsorbMouse = false, .ContentPadding = FMargin(0.0f)});
	// Every SlateIM slot has a default padding, which would make the line several pixels thick.
	SlateIM::Padding(FMargin(0.0f));
	SlateIM::Spacer(FVector2D(1.0f, 1.0f));
	SlateIM::EndBorder();
}

static void DrawDetailsFileText(const FString& Path, bool bFullPaths)
{
	DrawDetailsCell(GetDetailsFileName(Path, bFullPaths), 0.0f);
}

/** The bundle cell of a file row. Orange if the file is excluded by a subset, or is a cause of a SplitPair warning. */
static void DrawDetailsBundleCell(const FMountInspectorContainer& Container, FName OwningBundle, FName SubsetExcludedBundle, bool bNeededForMount)
{
	TStringBuilder<256> Text;
	if (OwningBundle.IsNone())
	{
		Text << TEXT("(none)");
	}
	else
	{
		Text << OwningBundle;
	}

	if (!SubsetExcludedBundle.IsNone())
	{
		Text << TEXT(", excluded by subset of ") << SubsetExcludedBundle;
	}

	const bool bWarning = !SubsetExcludedBundle.IsNone() || IsSplitPairCause(Container, OwningBundle, bNeededForMount);
	DrawDetailsCell(Text.ToView(), DetailsBundleWidth, bWarning ? GetWarningColor() : FSlateColor::UseForeground());
}

static void DrawDetailsGridHeader(bool bShowBundles)
{
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::BeginHorizontalStack();
	DrawDetailsCell(TEXTVIEW("TYPE"), DetailsTypeWidth, GetDimColor(), GetDetailsLabelStyle());
	DrawDetailsCell(TEXTVIEW("STATE"), DetailsStateWidth, GetDimColor(), GetDetailsLabelStyle());
	DrawDetailsCell(TEXTVIEW("ORDER"), DetailsOrderWidth, GetDimColor(), GetDetailsLabelStyle());
	if (bShowBundles)
	{
		DrawDetailsCell(TEXTVIEW("BUNDLE"), DetailsBundleWidth, GetDimColor(), GetDetailsLabelStyle());
	}
	DrawDetailsCell(TEXTVIEW("FILE"), 0.0f, GetDimColor(), GetDetailsLabelStyle());
	SlateIM::EndHorizontalStack();
	DrawDetailsSeparator();
}

/**
 * One row of the file grid. If FileNameWidth isn't 0, the file name has a column of that width, and the MountId and the provider
 * details fill the rest of the row.
 */
static void DrawDetailsFileRow(const FMountInspectorContainer& Container, EMountInspectorFileType FileType, const FMountInspectorFileEntry& File, bool bShowBundles, bool bFullPaths, float FileNameWidth)
{
	// The row fills the grid width. Otherwise it gets its desired width, which comes from text already wrapped at its last width, and the
	// text never widens.
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::BeginHorizontalStack();
	DrawDetailsCell(LexToString(FileType), DetailsTypeWidth);
	DrawDetailsCell(LexToString(File.State), DetailsStateWidth, GetStateColor(File.State));

	TStringBuilder<16> OrderText;
	if (File.Order != INDEX_NONE)
	{
		OrderText << File.Order;
	}
	else
	{
		OrderText << TEXT('-');
	}
	DrawDetailsCell(OrderText.ToView(), DetailsOrderWidth);

	if (bShowBundles)
	{
		const bool bNeededForMount = FileType == EMountInspectorFileType::Pak || FileType == EMountInspectorFileType::Utoc;
		DrawDetailsBundleCell(Container, File.OwningBundle, File.SubsetExcludedBundle, bNeededForMount);
	}

	if (FileNameWidth <= 0.0f)
	{
		DrawDetailsFileText(File.Path, bFullPaths);
		SlateIM::EndHorizontalStack();
		return;
	}

	DrawDetailsCell(GetDetailsFileName(File.Path, bFullPaths), FileNameWidth);

	// Only on-demand files have a MountId, so it goes with the details rather than in a column of its own.
	TStringBuilder<512> DetailsText;
	if (!File.MountId.IsEmpty())
	{
		DetailsText << TEXT("MountId=") << File.MountId;
	}

	for (const TPair<FString, FString>& Detail : File.Details)
	{
		if (DetailsText.Len() > 0)
		{
			DetailsText << TEXT("    ");
		}
		DetailsText << Detail.Key << TEXT('=') << Detail.Value;
	}

	SlateIM::Fill();
	SlateIM::MinWidth(DetailsInlineMinWidth);
	SlateIM::Padding(FMargin(DetailsInlineGap, DetailsSlotPadding, DetailsSlotPadding, DetailsSlotPadding));
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Text(DetailsText.ToView(), GetDimColor());
	SlateIM::EndHorizontalStack();
}

/**
 * The .ucas and .sig files, one row per file type and owner, so the partitions of a container (_s1.ucas, _s2.ucas, ...) share
 * a row unless their owners differ. They have no state, order or MountId of their own, and are only listed while bundles are
 * in use.
 */
static void DrawDetailsCompanionRows(const FMountInspectorContainer& Container, bool bFullPaths)
{
	struct FCompanionGroup
	{
		/** The file named in the row. The shortest name, which is the one without a partition suffix. */
		const FMountInspectorCompanionFile* File = nullptr;
		int32 NumFiles = 0;
	};

	TArray<FCompanionGroup, TInlineAllocator<4>> Groups;
	for (const FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
	{
		const FStringView Extension = FPathViews::GetExtension(CompanionFile.Path);
		FCompanionGroup* Group = Groups.FindByPredicate([&CompanionFile, Extension](const FCompanionGroup& Existing)
			{
				return Existing.File->bEditorOptional == CompanionFile.bEditorOptional
					&& Existing.File->OwningBundle == CompanionFile.OwningBundle
					&& Existing.File->SubsetExcludedBundle == CompanionFile.SubsetExcludedBundle
					&& FPathViews::GetExtension(Existing.File->Path).Equals(Extension, ESearchCase::IgnoreCase);
			});

		if (Group == nullptr)
		{
			Groups.Add({&CompanionFile, 1});
			continue;
		}

		++Group->NumFiles;
		if (CompanionFile.Path.Len() < Group->File->Path.Len())
		{
			Group->File = &CompanionFile;
		}
	}

	for (const FCompanionGroup& Group : Groups)
	{
		const FMountInspectorCompanionFile& CompanionFile = *Group.File;

		TStringBuilder<16> TypeText;
		if (CompanionFile.bEditorOptional)
		{
			TypeText << TEXT("o.");
		}
		TypeText << FPathViews::GetExtension(CompanionFile.Path);

		TStringBuilder<512> FileText;
		FileText << (bFullPaths ? FStringView(CompanionFile.Path) : FPathViews::GetCleanFilename(CompanionFile.Path));
		if (Group.NumFiles > 1)
		{
			FileText.Appendf(TEXT("  (+%d partitions)"), Group.NumFiles - 1);
		}

		SlateIM::HAlign(HAlign_Fill);
		SlateIM::BeginHorizontalStack();
		DrawDetailsCell(TypeText.ToView(), DetailsTypeWidth);
		DrawDetailsCell(TEXTVIEW(""), DetailsStateWidth);
		DrawDetailsCell(TEXTVIEW(""), DetailsOrderWidth);
		DrawDetailsBundleCell(Container, CompanionFile.OwningBundle, CompanionFile.SubsetExcludedBundle, /*bNeededForMount*/ !CompanionFile.bEditorOptional);
		DrawDetailsCell(FileText.ToView(), 0.0f);
		SlateIM::EndHorizontalStack();
	}
}

/** A label and its value, for the bundle fields. */
static void DrawDetailsField(FStringView Label, FStringView Value, FSlateColor Color = FSlateColor::UseForeground())
{
	DrawDetailsCell(Label, DetailsFieldLabelWidth, GetDimColor());
	DrawDetailsCell(Value, DetailsFieldValueWidth, Color);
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

/** The State, Mounted, IoStoreOnDemand, Progress and bundle warning fields of a bundle, two to a row. */
static void DrawDetailsBundleFields(const FMountInspectorBundle& Bundle, int32 NumContainersWithWarnings)
{
	SlateIM::BeginHorizontalStack();
	DrawDetailsField(TEXTVIEW("State"), LexToString(Bundle.State), GetBundleStateColor(Bundle.State));
	DrawDetailsField(TEXTVIEW("IoStoreOnDemand"), Bundle.bIoStoreOnDemand ? TEXTVIEW("Yes") : TEXTVIEW("No"));
	SlateIM::EndHorizontalStack();

	SlateIM::BeginHorizontalStack();
	DrawDetailsField(TEXTVIEW("Mounted"), Bundle.bMounted ? TEXTVIEW("Yes") : TEXTVIEW("No"));
	DrawDetailsCell(TEXTVIEW("Progress"), DetailsFieldLabelWidth, GetDimColor());
	if (Bundle.Progress.IsSet())
	{
		SlateIM::VAlign(VAlign_Center);
		SlateIM::MinWidth(DetailsProgressBarWidth);
		SlateIM::MaxWidth(DetailsProgressBarWidth);
		SlateIM::ProgressBar(*Bundle.Progress);

		TStringBuilder<16> ProgressText;
		ProgressText.Appendf(TEXT("  %.0f%%"), *Bundle.Progress * 100.0f);
		DrawDetailsCell(ProgressText.ToView(), 0.0f);
	}
	else
	{
		DrawDetailsCell(TEXTVIEW("-"), DetailsFieldValueWidth);
	}
	SlateIM::EndHorizontalStack();

	TStringBuilder<32> WarningsText;
	if (NumContainersWithWarnings > 0)
	{
		WarningsText << NumContainersWithWarnings << (NumContainersWithWarnings == 1 ? TEXT(" container") : TEXT(" containers"));
	}
	else
	{
		WarningsText << TEXT("None");
	}

	SlateIM::BeginHorizontalStack();
	DrawDetailsField(TEXTVIEW("Bundle warnings"), WarningsText.ToView(), NumContainersWithWarnings > 0 ? GetWarningColor() : FSlateColor::UseForeground());
	SlateIM::EndHorizontalStack();
}

} // namespace UE::MountInspector::Private

FMountInspectorSlateIMRenderer::FMountInspectorSlateIMRenderer()
	: BackgroundBrush(FLinearColor(0.02f, 0.02f, 0.02f, 1.0f))
	, DetailsBrush(FLinearColor(0.035f, 0.035f, 0.035f, 1.0f), 3.0f, FLinearColor(0.2f, 0.2f, 0.2f, 1.0f), 1.0f)
	, DetailsHeaderBrush(FLinearColor(0.06f, 0.06f, 0.06f, 1.0f))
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
	DrawFooter();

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
	FMountInspectorBundlesViewModel& BundlesView = ViewModel->GetBundlesView();
	const bool bUnbundledGroup = bBundlesTab && BundlesView.IsUnbundledGroupSelected();
	const bool bBundlesInUse = ViewModel->GetSnapshot().AreBundlesInUse();
	const bool bFullPaths = ViewModel->GetOptionValue(EMountInspectorOption::FullPaths);

	// The strip is one child of the panel, so the number of rows inside it can change with the selection without moving the
	// widgets that come after it.
	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::MinHeight(UE::MountInspector::Private::DetailsHeight);
	SlateIM::MaxHeight(UE::MountInspector::Private::DetailsHeight);
	SlateIM::BeginBorder(&DetailsBrush, {.Orientation = EOrientation::Orient_Vertical, .bAbsorbMouse = false, .ContentPadding = FMargin(1.0f)});

	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::BeginBorder(&DetailsHeaderBrush, {.Orientation = EOrientation::Orient_Horizontal, .bAbsorbMouse = false, .ContentPadding = FMargin(10.0f, 6.0f)});
	if (Container != nullptr)
	{
		const FString* Directory = nullptr;
		if (bBundlesTab)
		{
			const TConstArrayView<FMountInspectorBundleRow> Rows = BundlesView.GetRows();
			Directory = Rows.IsValidIndex(BundlesView.GetSelectedRow()) ? &Rows[BundlesView.GetSelectedRow()].Directory : nullptr;
		}
		else
		{
			const FMountInspectorContainersViewModel& ContainersView = ViewModel->GetContainersView();
			const TConstArrayView<FMountInspectorContainerRow> Rows = ContainersView.GetRows();
			Directory = Rows.IsValidIndex(ContainersView.GetSelectedRow()) ? &Rows[ContainersView.GetSelectedRow()].Directory : nullptr;
		}

		SlateIM::Padding(FMargin(0.0f, 0.0f, 24.0f, 0.0f));
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(Container->Name, FSlateColor::UseForeground(), UE::MountInspector::Private::GetDetailsHeaderStyle());
		SlateIM::Padding(FMargin(0.0f, 0.0f, 24.0f, 0.0f));
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(Directory != nullptr ? FStringView(*Directory) : FStringView(), UE::MountInspector::Private::GetDimColor());
		if (Container->BundleWarnings != EMountInspectorBundleWarnings::None)
		{
			TStringBuilder<64> WarningsText;
			WarningsText << TEXT("Bundle warnings: ");
			AppendBundleWarnings(Container->BundleWarnings, WarningsText);
			SlateIM::VAlign(VAlign_Center);
			SlateIM::Text(WarningsText.ToView(), UE::MountInspector::Private::GetWarningColor());
		}
	}
	else if (Bundle != nullptr)
	{
		TStringBuilder<128> BundleName;
		BundleName << Bundle->Name;
		SlateIM::Padding(FMargin(0.0f, 0.0f, 24.0f, 0.0f));
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(BundleName.ToView(), FSlateColor::UseForeground(), UE::MountInspector::Private::GetDetailsHeaderStyle());
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(BundlesView.GetBundleSummary(BundlesView.GetSelectedBundleIndex()), UE::MountInspector::Private::GetDimColor());
	}
	else if (bUnbundledGroup)
	{
		const bool bAnyMounted = BundlesView.GetSummary().NumUnbundledMounted > 0;
		SlateIM::Padding(FMargin(0.0f, 0.0f, 24.0f, 0.0f));
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(UE::MountInspector::Private::UnbundledGroupName, FSlateColor::UseForeground(), UE::MountInspector::Private::GetDetailsHeaderStyle());
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(BundlesView.GetUnbundledGroupSummary(), bAnyMounted ? UE::MountInspector::Private::GetWarningColor() : UE::MountInspector::Private::GetDimColor());
	}
	else
	{
		SlateIM::VAlign(VAlign_Center);
		SlateIM::Text(TEXTVIEW("Select a row to see its files"), UE::MountInspector::Private::GetDimColor());
	}
	SlateIM::EndBorder();

	if (Container == nullptr && Bundle == nullptr && !bUnbundledGroup)
	{
		SlateIM::EndBorder();
		return;
	}

	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Padding(FMargin(10.0f, 6.0f));
	SlateIM::BeginHorizontalStack();

	// Only the grid scrolls, so the actions stay in view.
	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::BeginScrollBox();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::BeginVerticalStack(/*bMaximizeContent*/ true);
	if (Container != nullptr)
	{
		UE::MountInspector::Private::DrawDetailsGridHeader(bBundlesInUse);
		// Scale 1 on the first draw, before the panel has been painted.
		const float PaintScale = RootWidget.IsValid() && RootWidget->GetPaintSpaceGeometry().Scale > 0.0f ? RootWidget->GetPaintSpaceGeometry().Scale : 1.0f;
		const float FileNameWidth = UE::MountInspector::Private::GetDetailsFileNameWidth(*Container, bFullPaths, PaintScale);
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			const EMountInspectorFileType FileType = static_cast<EMountInspectorFileType>(FileTypeIndex);
			const TOptional<FMountInspectorFileEntry>& File = Container->GetFile(FileType);
			if (File.IsSet())
			{
				UE::MountInspector::Private::DrawDetailsFileRow(*Container, FileType, *File, bBundlesInUse, bFullPaths, FileNameWidth);
			}
		}

		// Companions are only kept for the bundle checks.
		if (bBundlesInUse && !Container->CompanionFiles.IsEmpty())
		{
			UE::MountInspector::Private::DrawDetailsSeparator();
			SlateIM::Text(TEXTVIEW("COMPANIONS"), UE::MountInspector::Private::GetDimColor(), UE::MountInspector::Private::GetDetailsLabelStyle());
			UE::MountInspector::Private::DrawDetailsCompanionRows(*Container, bFullPaths);
		}
	}
	else if (Bundle != nullptr)
	{
		UE::MountInspector::Private::DrawDetailsBundleFields(*Bundle, BundlesView.GetNumContainersWithWarnings(BundlesView.GetSelectedBundleIndex()));
	}
	else if (bUnbundledGroup)
	{
		SlateIM::HAlign(HAlign_Fill);
		SlateIM::Text(TEXTVIEW("Files no bundle owns, because no FileRegex matches them or because a bundle's selected subset excludes them. Sources without FileRegex patterns, such as Valkyrie or platform chunks, can still deliver them."));
	}
	SlateIM::EndVerticalStack();
	SlateIM::EndScrollBox();

	// The column is only drawn when it has an action, so the details have the whole width otherwise. A bundle's containers are
	// already listed under it, so only a container or the unbundled group can be shown in Containers.
	if (bBundlesTab && (Container != nullptr || bUnbundledGroup))
	{
		SlateIM::MinWidth(UE::MountInspector::Private::DetailsActionsWidth);
		SlateIM::MaxWidth(UE::MountInspector::Private::DetailsActionsWidth);
		SlateIM::Padding(FMargin(16.0f, 0.0f, 0.0f, 0.0f));
		SlateIM::BeginVerticalStack();
		SlateIM::Text(TEXTVIEW("ACTIONS"), UE::MountInspector::Private::GetDimColor(), UE::MountInspector::Private::GetDetailsLabelStyle());
		SlateIM::HAlign(HAlign_Fill);
		if (SlateIM::Button(TEXTVIEW("Show in Containers")))
		{
			ViewModel->ShowSelectionInContainers();
		}
		SlateIM::EndVerticalStack();
	}

	SlateIM::EndHorizontalStack();
	SlateIM::EndBorder();
}

void FMountInspectorSlateIMRenderer::DrawFooter()
{
	SlateIM::AutoSize();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	SlateIM::Text(ViewModel->GetSnapshot().AreBundlesInUse()
		? TEXTVIEW("F5 / Y: refresh    F2 / X: state filter    Ctrl+Tab / RB, LB: tab    Left / Right: collapse, expand    Ctrl+Enter / R3: show in Containers    View: options    Up / Down: select    Esc / B: close")
		: TEXTVIEW("F5 / Y: refresh    F2 / X: state filter    View: options    Up / Down: select    Esc / B: close"),
		UE::MountInspector::Private::GetDimColor());
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
