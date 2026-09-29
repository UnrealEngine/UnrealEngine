// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPlayerInputEventsTab.h"

#include "Brushes/SlateColorBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerModel.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SPlayerInputEventsTab"

namespace InputEventsTab
{
	static const float FrameColumnWidth   = 70.f;
	static const float SourceColumnWidth  = 80.f;
	static const float EventColumnWidth   = 190.f;
	static const float KeyColumnWidth     = 150.f;
	static const float PCColumnWidth      = 120.f;
	static const float HandlerColumnWidth = 210.f;
}

// ── Helpers ───────────────────────────────────────────────────────────────────

// Slate row style: dark blue tint to distinguish from Player rows.
static const FTableRowStyle& GetSlateRowStyle()
{
	static const FTableRowStyle Style = FTableRowStyle(FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row"))
		.SetEvenRowBackgroundBrush(FSlateColorBrush(FLinearColor(0.05f, 0.05f, 0.13f)))
		.SetOddRowBackgroundBrush(FSlateColorBrush(FLinearColor(0.04f, 0.04f, 0.10f)));
	return Style;
}

// Compact value display: omit trailing zero axes.
static FString FormatInputValue(const FVector& V)
{
	if (V.Z != 0.f) { return FString::Printf(TEXT("%.3f, %.3f, %.3f"), V.X, V.Y, V.Z); }
	if (V.Y != 0.f) { return FString::Printf(TEXT("%.3f, %.3f"), V.X, V.Y); }
	return FString::Printf(TEXT("%.3f"), V.X);
}

// Text/color for device connection states; mirrors the Input Devices tab.
static FText GetDeviceConnectionStateText(EInputDebugDeviceConnectionState State)
{
	switch (State)
	{
		case EInputDebugDeviceConnectionState::Connected:    return LOCTEXT("DeviceStateConnected",    "Connected");
		case EInputDebugDeviceConnectionState::Disconnected: return LOCTEXT("DeviceStateDisconnected", "Disconnected");
		case EInputDebugDeviceConnectionState::Unknown:      return LOCTEXT("DeviceStateUnknown",      "Unknown");
		default:                                             return LOCTEXT("DeviceStateInvalid",      "Invalid");
	}
}

static FLinearColor GetDeviceConnectionStateColor(EInputDebugDeviceConnectionState State)
{
	switch (State)
	{
		case EInputDebugDeviceConnectionState::Connected:    return FLinearColor(0.2f, 0.9f, 0.2f);
		case EInputDebugDeviceConnectionState::Disconnected: return FLinearColor(0.9f, 0.2f, 0.2f);
		case EInputDebugDeviceConnectionState::Unknown:      return FLinearColor(0.9f, 0.5f, 0.1f);
		default:                                             return FLinearColor(0.9f, 0.1f, 0.1f);
	}
}

// Device rows: hardware identifier plus the device id, or just the id when unknown.
static FString FormatDeviceLabel(const FInputDebugEventRecord& Record)
{
	if (!Record.HardwareDeviceIdentifierName.IsNone())
	{
		return FString::Printf(TEXT("%s (Id %d)"), *Record.HardwareDeviceIdentifierName.ToString(), Record.InputDeviceId);
	}
	return FString::Printf(TEXT("Device Id %d"), Record.InputDeviceId);
}

// Hyperlink to the asset when host navigation is available, plain text otherwise.
static TSharedRef<SWidget> MakeAssetWidget(const FString& Name, const FSoftObjectPath& AssetPath,
	const FInputDebugUIExtensions& Extensions, const FHyperlinkStyle* LinkStyle = nullptr)
{
	if (!AssetPath.IsNull() && Extensions.CanNavigateToAssets())
	{
		FSimpleDelegate OnNavigate = FSimpleDelegate::CreateLambda([AssetPath, Navigate = Extensions.OnNavigateToAsset]()
		{
			Navigate.ExecuteIfBound(AssetPath);
		});

		if (LinkStyle)
		{
			return SNew(SHyperlink)
				.Text(FText::FromString(Name))
				.Style(LinkStyle)
				.OnNavigate(OnNavigate);
		}
		return SNew(SHyperlink)
			.Text(FText::FromString(Name))
			.OnNavigate(OnNavigate);
	}
	return SNew(STextBlock).Text(FText::FromString(Name));
}

// ── Row widget ────────────────────────────────────────────────────────────────

namespace
{

class SUnifiedInputEventRow : public SMultiColumnTableRow<TSharedPtr<const FInputDebugEventRecord>>
{
public:
	SLATE_BEGIN_ARGS(SUnifiedInputEventRow) {}
		SLATE_ARGUMENT(TSharedPtr<const FInputDebugEventRecord>, Item)
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
		Extensions = InArgs._Extensions;
		FSuperRowType::FArguments SuperArgs = FSuperRowType::FArguments().Padding(FMargin(2.f, 1.f));
		if (Item->Source == EInputDebugEventSource::Slate
			|| Item->Source == EInputDebugEventSource::SlateMouseCapture
			|| Item->Source == EInputDebugEventSource::SlatePreProcess)
		{
			SuperArgs.Style(&GetSlateRowStyle());
		}
		SMultiColumnTableRow<TSharedPtr<const FInputDebugEventRecord>>::Construct(SuperArgs, InOwnerTableView);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		check(Item.IsValid());

		const bool bIsFlush        = (Item->Source == EInputDebugEventSource::PlayerFlush);
		const bool bIsMouseCapture = (Item->Source == EInputDebugEventSource::SlateMouseCapture);
		const bool bIsPreProcess   = (Item->Source == EInputDebugEventSource::SlatePreProcess);
		const bool bIsDeviceEvent  = (Item->Source == EInputDebugEventSource::DeviceConnection
			|| Item->Source == EInputDebugEventSource::DevicePairing);
		static const FLinearColor FlushColor(0.9f, 0.2f, 0.2f);
		static const FLinearColor DimColor(0.5f, 0.5f, 0.5f);
		static const FLinearColor PreProcessColor(1.0f, 0.55f, 0.15f); // orange — pre-processor consumption
		static const FLinearColor DeviceColor(0.8f, 0.5f, 1.0f);       // purple — device connection/pairing

		// ── Frame ────────────────────────────────────────────────────────────
		if (ColumnName == TEXT("Frame"))
		{
			return SNew(STextBlock)
				.Text(FText::AsNumber(Item->FrameNumber))
				.Font(FAppStyle::GetFontStyle(bIsFlush ? "NormalFontBold" : "NormalFont"))
				.ColorAndOpacity(bIsFlush ? FlushColor : DimColor);
		}

		// ── Source ───────────────────────────────────────────────────────────
		if (ColumnName == TEXT("Source"))
		{
			FText SourceText;
			FLinearColor SourceColor;
			switch (Item->Source)
			{
			case EInputDebugEventSource::Slate:
			case EInputDebugEventSource::SlateMouseCapture:
				SourceText  = LOCTEXT("SourceSlate",  "Slate");
				SourceColor = FLinearColor(0.4f, 0.7f, 1.0f);   // blue
				break;
			case EInputDebugEventSource::SlatePreProcess:
				SourceText  = LOCTEXT("SourceSlatePre", "PreProc");
				SourceColor = PreProcessColor;                  // orange
				break;
			case EInputDebugEventSource::Player:
				SourceText  = LOCTEXT("SourcePlayer", "Player");
				SourceColor = FLinearColor(0.6f, 0.9f, 0.6f);   // green
				break;
			case EInputDebugEventSource::PlayerFlush:
				SourceText  = LOCTEXT("SourcePlayer", "Player");
				SourceColor = FlushColor;
				break;
			case EInputDebugEventSource::DeviceConnection:
			case EInputDebugEventSource::DevicePairing:
				SourceText  = LOCTEXT("SourceDevice", "Device");
				SourceColor = DeviceColor;
				break;
			}
			return SNew(STextBlock)
				.Text(SourceText)
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(SourceColor);
		}

		// ── Event / Action ───────────────────────────────────────────────────
		if (ColumnName == TEXT("Event"))
		{
			if (bIsFlush)
			{
				return SNew(STextBlock)
					.Text(LOCTEXT("FlushLabel", "--- Input Flushed ---"))
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(FlushColor);
			}

			if (bIsMouseCapture)
			{
				const bool bCaptured = Item->bReplyHandled;
				return SNew(STextBlock)
					.Text(bCaptured ? LOCTEXT("MouseCaptured", "Mouse Captured") : LOCTEXT("MouseCaptureLost", "Mouse Capture Lost"))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(bCaptured ? FLinearColor(0.2f, 0.9f, 0.2f) : FLinearColor(0.9f, 0.6f, 0.2f));
			}

			if (bIsPreProcess)
			{
				return SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("PreProcConsumedFmt", "Consumed: {0}"), FText::FromString(Item->SlateEventTypeText)))
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(PreProcessColor);
			}

			if (Item->Source == EInputDebugEventSource::DeviceConnection)
			{
				return SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("DeviceConnectionFmt", "Device {0}"),
						GetDeviceConnectionStateText(Item->DeviceConnectionState)))
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(GetDeviceConnectionStateColor(Item->DeviceConnectionState));
			}

			if (Item->Source == EInputDebugEventSource::DevicePairing)
			{
				return SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("DevicePairingFmt", "Paired: User {0} -> {1}"),
						FText::AsNumber(Item->PreviousPlatformUserId), FText::AsNumber(Item->PlatformUserId)))
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(DeviceColor);
			}

			if (Item->Source == EInputDebugEventSource::Slate)
			{
				return SNew(STextBlock)
					.Text(FText::FromString(Item->SlateEventTypeText))
					.Font(FAppStyle::GetFontStyle("NormalFont"));
			}

			// Player — action name; hyperlink when an asset was resolved and the host can navigate.
			return MakeAssetWidget(Item->ActionName, Item->ActionAssetPath, Extensions);
		}

		// ── Key ──────────────────────────────────────────────────────────────
		if (ColumnName == TEXT("Key"))
		{
			if (bIsFlush || bIsMouseCapture || bIsDeviceEvent || Item->Source == EInputDebugEventSource::Player)
			{
				return SNew(STextBlock).Text(FText::GetEmpty());
			}
			return SNew(STextBlock)
				.Text(Item->Key.IsValid() ? FText::FromString(Item->Key.ToString()) : FText::GetEmpty())
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f));
		}

		// ── Player Controller ─────────────────────────────────────────────────
		if (ColumnName == TEXT("PC"))
		{
			if (bIsDeviceEvent)
			{
				return SNew(STextBlock)
					.Text(Item->PlatformUserId >= 0
						? FText::Format(LOCTEXT("DeviceUserFmt", "User {0}"), FText::AsNumber(Item->PlatformUserId))
						: FText::GetEmpty())
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f));
			}

			return SNew(STextBlock)
				.Text(FText::FromString(Item->PlayerControllerName))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f));
		}

		// ── Handler / Component ──────────────────────────────────────────────
		if (ColumnName == TEXT("Handler"))
		{
			if (bIsFlush)
			{
				return SNew(STextBlock).Text(FText::GetEmpty());
			}

			if (bIsDeviceEvent)
			{
				return SNew(STextBlock)
					.Text(FText::FromString(FormatDeviceLabel(*Item)))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(DeviceColor);
			}

			if (bIsMouseCapture)
			{
				return SNew(STextBlock)
					.Text(Item->HandlerWidgetType.IsEmpty() ? FText::GetEmpty() : FText::FromString(Item->HandlerWidgetType))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.9f, 0.9f, 0.2f));  // yellow
			}

			if (bIsPreProcess)
			{
				return SNew(STextBlock)
					.Text(Item->PreprocessorName.IsEmpty()
						? LOCTEXT("UnknownPreprocessor", "<unknown processor>")
						: FText::FromString(Item->PreprocessorName))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(PreProcessColor);
			}

			if (Item->Source == EInputDebugEventSource::Slate)
			{
				if (Item->HandlerWidgetType.IsEmpty())
				{
					return SNew(STextBlock)
						.Text(LOCTEXT("NoHandler", "—"))
						.ColorAndOpacity(FLinearColor(0.4f, 0.4f, 0.4f));
				}

				FString WidgetLabel = Item->HandlerWidgetType;
				if (!Item->UserWidgetName.IsEmpty())
				{
					WidgetLabel = FString::Printf(TEXT("%s (%s)"), *Item->HandlerWidgetType, *Item->UserWidgetName);
				}

				if (!Item->UserWidgetAssetPath.IsNull() && Extensions.CanNavigateToAssets())
				{
					static const FHyperlinkStyle BlueLinkStyle = []()
					{
						FHyperlinkStyle Style = FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
						Style.SetTextStyle(FTextBlockStyle(Style.TextStyle)
							.SetColorAndOpacity(FSlateColor(FLinearColor(0.2f, 0.6f, 1.0f))));
						return Style;
					}();
					return MakeAssetWidget(WidgetLabel, Item->UserWidgetAssetPath, Extensions, &BlueLinkStyle);
				}

				return SNew(STextBlock)
					.Text(FText::FromString(WidgetLabel))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.9f, 0.9f, 0.2f));  // yellow
			}

			// Player event — input component name
			return SNew(STextBlock)
				.Text(FText::FromString(Item->InputComponentName))
				.Font(FAppStyle::GetFontStyle("NormalFont"));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<const FInputDebugEventRecord> Item;
	FInputDebugUIExtensions Extensions;
};

} // anonymous namespace

// ── Construct / Destruct ──────────────────────────────────────────────────────

void SPlayerInputEventsTab::Construct(const FArguments& InArgs)
{
	Extensions = InArgs._Extensions;

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		+ SHeaderRow::Column("Frame")
		.DefaultLabel(LOCTEXT("ColFrame", "Frame"))
		.ManualWidth(InputEventsTab::FrameColumnWidth)

		+ SHeaderRow::Column("Source")
		.DefaultLabel(LOCTEXT("ColSource", "Source"))
		.ManualWidth(InputEventsTab::SourceColumnWidth)

		+ SHeaderRow::Column("Event")
		.DefaultLabel(LOCTEXT("ColEvent", "Event / Action"))
		.ManualWidth(InputEventsTab::EventColumnWidth)

		+ SHeaderRow::Column("Key")
		.DefaultLabel(LOCTEXT("ColKey", "Key"))
		.ManualWidth(InputEventsTab::KeyColumnWidth)

		+ SHeaderRow::Column("PC")
		.DefaultLabel(LOCTEXT("ColPC", "Player Controller"))
		.ManualWidth(InputEventsTab::PCColumnWidth)

		+ SHeaderRow::Column("Handler")
		.DefaultLabel(LOCTEXT("ColHandler", "Handler / Component"))
		.ManualWidth(InputEventsTab::HandlerColumnWidth);

	TSharedRef<SVerticalBox> VBox = SNew(SVerticalBox)

		// Toolbar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 4.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("ClearBtn", "Clear"))
				.OnClicked_Lambda([]() -> FReply
				{
					FPlayerInputDebuggerModel::Get().ClearEventLog();
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("ResumeScrollBtn", "Resume Scroll"))
				.IsEnabled_Lambda([this]() { return SelectedItem.IsValid(); })
				.ToolTipText(LOCTEXT("ResumeScrollTip", "Clear the current selection and resume auto-scrolling to new events"))
				.OnClicked_Lambda([this]() -> FReply
				{
					SelectedItem.Reset();
					ListView->ClearSelection();
					RebuildDetails();
					if (bAutoScroll && !LogItems.IsEmpty())
					{
						ListView->RequestScrollIntoView(LogItems.Last());
					}
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return bAutoScroll ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bAutoScroll = (State == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock).Text(LOCTEXT("AutoScrollLabel", "Auto-scroll"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return bIgnoreDebuggerWindowEvents ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bIgnoreDebuggerWindowEvents = (State == ECheckBoxState::Checked);
				})
				.ToolTipText(LOCTEXT("IgnoreDebuggerTip", "Hide events routed to this debugger's own window. Only relevant when attached to this process."))
				[
					SNew(STextBlock).Text(LOCTEXT("IgnoreDebuggerLabel", "Ignore events on this window"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return IsEventFilterFlagSet(UE::PlayerInputDebugger::EEventFilter::IncludeZeroValueLegacyEvents) ? ECheckBoxState::Unchecked : ECheckBoxState::Checked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					SetEventFilterFlag(UE::PlayerInputDebugger::EEventFilter::IncludeZeroValueLegacyEvents, State != ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock).Text(LOCTEXT("FilterZeroLegacyLabel", "Filters Legacy Inputs"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return IsEventFilterFlagSet(UE::PlayerInputDebugger::EEventFilter::IncludeMouseFocusEvents) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					SetEventFilterFlag(UE::PlayerInputDebugger::EEventFilter::IncludeMouseFocusEvents, State == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock).Text(LOCTEXT("FilterMouseFocusLabel", "Show Mouse Focus Events"))
				]
			]
		];

	VBox->AddSlot()
	.FillHeight(1.f)
	[
		SAssignNew(ListView, SListView<TSharedPtr<const FInputDebugEventRecord>>)
		.ListItemsSource(&LogItems)
		.OnGenerateRow(this, &SPlayerInputEventsTab::OnGenerateRow)
		.HeaderRow(HeaderRow)
		.SelectionMode(ESelectionMode::Single)
		.OnSelectionChanged_Lambda([this](TSharedPtr<const FInputDebugEventRecord> Item, ESelectInfo::Type)
		{
			SelectedItem = Item;
			RebuildDetails();
		})
	];

	VBox->AddSlot()
	.AutoHeight()
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SBox)
			.MaxDesiredHeight(200.f)
			[
				SAssignNew(DetailsBox, SBox)
			]
		]
	];

	ChildSlot[ VBox ];

	FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	Model.OnEventLogAppended().AddSP(this, &SPlayerInputEventsTab::OnEventLogAppended);
	Model.OnEventLogCleared().AddSP(this, &SPlayerInputEventsTab::OnEventLogCleared);
	AppendRecords(Model.GetEventLog());

	RebuildDetails();
}

SPlayerInputEventsTab::~SPlayerInputEventsTab()
{
	if (FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet())
	{
		Model->OnEventLogAppended().RemoveAll(this);
		Model->OnEventLogCleared().RemoveAll(this);
	}
}

bool SPlayerInputEventsTab::IsEventFilterFlagSet(const uint32 Flag) const
{
	const FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet();
	return Model && (Model->GetEventFilterFlags() & Flag) != 0;
}

void SPlayerInputEventsTab::SetEventFilterFlag(const uint32 Flag, const bool bSet)
{
	FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const uint32 Flags = Model.GetEventFilterFlags();
	Model.SetEventFilterFlags(bSet ? (Flags | Flag) : (Flags & ~Flag));
}

void SPlayerInputEventsTab::OnEventLogCleared()
{
	LogItems.Empty();
	SelectedItem.Reset();
	if (ListView.IsValid())
	{
		ListView->ClearSelection();
		ListView->RequestListRefresh();
	}
	RebuildDetails();
}

void SPlayerInputEventsTab::OnEventLogAppended(const TArrayView<const FRecordPtr> Records)
{
	AppendRecords(Records);
}

bool SPlayerInputEventsTab::ShouldDisplayRecord(const FInputDebugEventRecord& Record) const
{
	// Hide events routed to our own window (only matches when the capture runs
	// in this process; remote window titles simply never match).
	if (bIgnoreDebuggerWindowEvents && !Record.RoutedWindowTitle.IsEmpty() && FSlateApplication::IsInitialized())
	{
		const TSharedRef<SWidget> Self = ConstCastSharedRef<SWidget>(AsShared());
		if (TSharedPtr<SWindow> OwnWindow = FSlateApplication::Get().FindWidgetWindow(Self))
		{
			if (OwnWindow->GetTitle().ToString() == Record.RoutedWindowTitle)
			{
				return false;
			}
		}
	}

	return true;
}

void SPlayerInputEventsTab::AppendRecords(const TArrayView<const FRecordPtr> Records)
{
	bool bAnyAdded = false;
	for (const FRecordPtr& Record : Records)
	{
		if (ShouldDisplayRecord(*Record))
		{
			LogItems.Add(Record);
			bAnyAdded = true;
		}
	}

	// The view keeps at most the model's capacity in visible records, so it
	// cannot outgrow a capacity a script lowered. With a filter active it can
	// still show records the model has already trimmed.
	const int32 Excess = LogItems.Num() - FPlayerInputDebuggerModel::Get().GetEventLogCapacity();
	if (Excess > 0)
	{
		LogItems.RemoveAt(0, Excess, EAllowShrinking::No);
	}

	if ((!bAnyAdded && Excess <= 0) || !ListView.IsValid())
	{
		return;
	}
	ListView->RequestListRefresh();

	if (bAutoScroll && !SelectedItem.IsValid() && !LogItems.IsEmpty())
	{
		ListView->RequestScrollIntoView(LogItems.Last());
	}
}

// ── Row generation ────────────────────────────────────────────────────────────

TSharedRef<ITableRow> SPlayerInputEventsTab::OnGenerateRow(TSharedPtr<const FInputDebugEventRecord> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SUnifiedInputEventRow, OwnerTable)
		.Item(Item)
		.Extensions(Extensions);
}

// ── Details panel ────────────────────────────────────────────────────────────

void SPlayerInputEventsTab::RebuildDetails()
{
	if (!SelectedItem.IsValid())
	{
		DetailsBox->SetContent(
			SNew(SBox).Padding(FMargin(8.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoSelection", "Select a row to view details."))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			]
		);
		return;
	}

	if (SelectedItem->Source == EInputDebugEventSource::PlayerFlush)
	{
		TSharedRef<SVerticalBox> FlushBox = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(8.f, 8.f, 8.f, 4.f))
			[
				SNew(STextBlock)
				.Text(FText::Format(
					LOCTEXT("FlushDetails", "Input Flush — Frame {0}  ({1})"),
					FText::AsNumber(SelectedItem->FrameNumber),
					FText::FromString(SelectedItem->PlayerControllerName)))
				.ColorAndOpacity(FLinearColor(0.9f, 0.2f, 0.2f))
			];

		if (!SelectedItem->ScriptCallstack.IsEmpty())
		{
			FlushBox->AddSlot()
			.AutoHeight()
			.Padding(FMargin(8.f, 4.f, 8.f, 2.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FlushScriptCallstackLabel", "Script Callstack:"))
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
			];

			FlushBox->AddSlot()
			.FillHeight(1.f)
			.Padding(FMargin(8.f, 0.f, 8.f, 8.f))
			[
				SNew(SMultiLineEditableTextBox)
				.IsReadOnly(true)
				.AllowMultiLine(true)
				.AlwaysShowScrollbars(true)
				.Text(FText::FromString(SelectedItem->ScriptCallstack))
			];
		}
		else
		{
			FlushBox->AddSlot()
			.AutoHeight()
			.Padding(FMargin(8.f, 4.f, 8.f, 8.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FlushNoScriptCallstack", "(Flush was not invoked from script.)"))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			];
		}

		DetailsBox->SetContent(FlushBox);
		return;
	}

	TSharedPtr<const FInputDebugEventRecord> Item = SelectedItem;

	auto MakeRow = [](const FText& Label, TSharedRef<SWidget> Value) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.MinDesiredWidth(170.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				Value
			];
	};

	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox);
	auto AddRow = [&](const FText& Label, TSharedRef<SWidget> Value)
	{
		ScrollBox->AddSlot().Padding(FMargin(8.f, 3.f))[ MakeRow(Label, Value) ];
	};

	AddRow(LOCTEXT("DetailFrame", "Frame:"),
		SNew(STextBlock).Text(FText::AsNumber(Item->FrameNumber)));

	if (Item->Source == EInputDebugEventSource::Slate)
	{
		AddRow(LOCTEXT("DetailSource",     "Source:"),
			SNew(STextBlock).Text(LOCTEXT("SourceSlate", "Slate"))
				.ColorAndOpacity(FLinearColor(0.4f, 0.7f, 1.0f)));
		AddRow(LOCTEXT("DetailEventType",  "Event Type:"),
			SNew(STextBlock).Text(FText::FromString(Item->SlateEventTypeText)));
		AddRow(LOCTEXT("DetailKey",        "Key:"),
			SNew(STextBlock).Text(Item->Key.IsValid() ? FText::FromString(Item->Key.ToString()) : FText::GetEmpty()));
		AddRow(LOCTEXT("DetailValue",      "Value:"),
			SNew(STextBlock).Text(FText::FromString(FString::SanitizeFloat(Item->RawValue))));
		AddRow(LOCTEXT("DetailHandler",    "Handler Widget:"),
			MakeAssetWidget(Item->UserWidgetName.IsEmpty()
				? Item->HandlerWidgetType
				: FString::Printf(TEXT("%s (%s)"), *Item->HandlerWidgetType, *Item->UserWidgetName),
				Item->UserWidgetAssetPath, Extensions));
		AddRow(LOCTEXT("DetailReply",      "Reply Handled:"),
			SNew(STextBlock).Text(Item->bReplyHandled ? LOCTEXT("Yes","Yes") : LOCTEXT("No","No"))
				.ColorAndOpacity(Item->bReplyHandled ? FLinearColor(0.2f,0.9f,0.2f) : FLinearColor(0.5f,0.5f,0.5f)));
		if (!Item->AdditionalContent.IsEmpty())
		{
			AddRow(LOCTEXT("DetailAdditional", "Additional:"),
				SNew(STextBlock).Text(FText::FromString(Item->AdditionalContent)));
		}
	}
	else if (Item->Source == EInputDebugEventSource::SlateMouseCapture)
	{
		const bool bCaptured = Item->bReplyHandled;
		AddRow(LOCTEXT("DetailSource",        "Source:"),
			SNew(STextBlock).Text(LOCTEXT("SourceSlate", "Slate"))
				.ColorAndOpacity(FLinearColor(0.4f, 0.7f, 1.0f)));
		AddRow(LOCTEXT("DetailMouseCapEvent", "Event:"),
			SNew(STextBlock)
				.Text(bCaptured ? LOCTEXT("MouseCaptured", "Mouse Captured") : LOCTEXT("MouseCaptureLost", "Mouse Capture Lost"))
				.ColorAndOpacity(bCaptured ? FLinearColor(0.2f, 0.9f, 0.2f) : FLinearColor(0.9f, 0.6f, 0.2f)));
		AddRow(LOCTEXT("DetailCapWidget",     "Capturing Widget:"),
			SNew(STextBlock).Text(FText::FromString(Item->HandlerWidgetType)));
	}
	else if (Item->Source == EInputDebugEventSource::SlatePreProcess)
	{
		static const FLinearColor PreProcessColor(1.0f, 0.55f, 0.15f);
		AddRow(LOCTEXT("DetailSource",     "Source:"),
			SNew(STextBlock).Text(LOCTEXT("SourceSlatePreFull", "Slate (Input Pre-Processor)"))
				.ColorAndOpacity(PreProcessColor));
		AddRow(LOCTEXT("DetailPreProcEventType", "Event Type:"),
			SNew(STextBlock).Text(FText::FromString(Item->SlateEventTypeText)));
		AddRow(LOCTEXT("DetailPreProcName",      "Consumed By:"),
			SNew(STextBlock)
				.Text(Item->PreprocessorName.IsEmpty()
					? LOCTEXT("UnknownPreprocessor", "<unknown processor>")
					: FText::FromString(Item->PreprocessorName))
				.ColorAndOpacity(PreProcessColor));
		AddRow(LOCTEXT("DetailKey",        "Key:"),
			SNew(STextBlock).Text(Item->Key.IsValid() ? FText::FromString(Item->Key.ToString()) : FText::GetEmpty()));
		AddRow(LOCTEXT("DetailValue",      "Value:"),
			SNew(STextBlock).Text(FText::FromString(FString::SanitizeFloat(Item->RawValue))));
		AddRow(LOCTEXT("DetailPreProcNote", "Note:"),
			SNew(STextBlock)
				.Text(LOCTEXT("PreProcNoteText", "This event was consumed by an input pre-processor and did not reach Slate widget routing or the player input pipeline."))
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.AutoWrapText(true));
	}
	else if (Item->Source == EInputDebugEventSource::DeviceConnection
		|| Item->Source == EInputDebugEventSource::DevicePairing)
	{
		static const FLinearColor DeviceColor(0.8f, 0.5f, 1.0f);
		const bool bIsPairing = (Item->Source == EInputDebugEventSource::DevicePairing);

		AddRow(LOCTEXT("DetailSource",     "Source:"),
			SNew(STextBlock).Text(LOCTEXT("SourceDevice", "Device"))
				.ColorAndOpacity(DeviceColor));
		if (bIsPairing)
		{
			AddRow(LOCTEXT("DetailDeviceEvent", "Event:"),
				SNew(STextBlock).Text(LOCTEXT("DevicePairingChanged", "Pairing Changed"))
					.ColorAndOpacity(DeviceColor));
		}
		else
		{
			AddRow(LOCTEXT("DetailDeviceEvent", "Event:"),
				SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("DeviceConnectionFmt", "Device {0}"),
						GetDeviceConnectionStateText(Item->DeviceConnectionState)))
					.ColorAndOpacity(GetDeviceConnectionStateColor(Item->DeviceConnectionState)));
		}
		AddRow(LOCTEXT("DetailDeviceId",   "Input Device Id:"),
			SNew(STextBlock).Text(FText::AsNumber(Item->InputDeviceId)));
		AddRow(LOCTEXT("DetailHardwareId", "Hardware Identifier:"),
			SNew(STextBlock).Text(FText::FromName(Item->HardwareDeviceIdentifierName)));
		AddRow(LOCTEXT("DetailInputClass", "Input Class:"),
			SNew(STextBlock).Text(FText::FromName(Item->InputClassName)));
		if (bIsPairing)
		{
			AddRow(LOCTEXT("DetailPlatformUser", "Platform User:"),
				SNew(STextBlock).Text(FText::Format(LOCTEXT("PairedUserChangeFmt", "{0} -> {1}"),
					FText::AsNumber(Item->PreviousPlatformUserId), FText::AsNumber(Item->PlatformUserId))));
		}
		else
		{
			AddRow(LOCTEXT("DetailPlatformUser", "Platform User:"),
				SNew(STextBlock).Text(FText::AsNumber(Item->PlatformUserId)));
		}
	}
	else
	{
		AddRow(LOCTEXT("DetailSource",     "Source:"),
			SNew(STextBlock).Text(LOCTEXT("SourcePlayer", "Player"))
				.ColorAndOpacity(FLinearColor(0.6f, 0.9f, 0.6f)));
		AddRow(LOCTEXT("DetailPC",         "Player Controller:"),
			SNew(STextBlock).Text(FText::FromString(Item->PlayerControllerName)));
		AddRow(LOCTEXT("DetailComponent",  "Input Component:"),
			SNew(STextBlock).Text(FText::FromString(Item->InputComponentName)));
		AddRow(LOCTEXT("DetailPriority",   "Priority:"),
			SNew(STextBlock).Text(FText::AsNumber(Item->InputComponentPriority)));
		AddRow(LOCTEXT("DetailOwner",      "Owner:"),
			MakeAssetWidget(Item->OwnerName, Item->OwnerAssetPath, Extensions));
		AddRow(LOCTEXT("DetailListener",   "Listening Object:"),
			MakeAssetWidget(Item->ListeningObjectName, Item->ListeningObjectAssetPath, Extensions));
		AddRow(LOCTEXT("DetailAction",     "Action:"),
			MakeAssetWidget(Item->ActionName, Item->ActionAssetPath, Extensions));
		AddRow(LOCTEXT("DetailValue",      "Value:"),
			SNew(STextBlock).Text(FText::FromString(FormatInputValue(Item->InputValue))));
	}

	DetailsBox->SetContent(ScrollBox);
}

#undef LOCTEXT_NAMESPACE
