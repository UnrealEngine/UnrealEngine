// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SEnhancedInputTab.h"

#include "IInputDebugSession.h"
#include "PlayerInputDebuggerMessages.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SEnhancedInputTab"

namespace EnhancedInputTab
{
	static const float PriorityColumnWidth = 65.f;
	static const float ContextColumnWidth  = 200.f;
	static const float ActionColumnWidth   = 200.f;
	static const float KeyColumnWidth      = 160.f;
	static const float StateColumnWidth    = 90.f;
	static const float ValueColumnWidth    = 150.f;
}

static FSlateColor GetTriggerEventColor(EInputDebugTriggerEvent TriggerEvent)
{
	switch (TriggerEvent)
	{
		case EInputDebugTriggerEvent::Triggered: return FLinearColor(0.2f, 0.9f, 0.2f);  // green
		case EInputDebugTriggerEvent::Started:   return FLinearColor(0.2f, 0.8f, 0.9f);  // cyan
		case EInputDebugTriggerEvent::Ongoing:   return FLinearColor(0.9f, 0.9f, 0.2f);  // yellow
		case EInputDebugTriggerEvent::Canceled:  return FLinearColor(0.9f, 0.2f, 0.2f);  // red
		case EInputDebugTriggerEvent::Completed: return FLinearColor(0.5f, 0.5f, 0.5f);  // gray
		default: return FLinearColor(0.8f, 0.8f, 0.8f);                                  // None - dim white
	}
}

static FText GetTriggerEventName(EInputDebugTriggerEvent TriggerEvent)
{
	switch (TriggerEvent)
	{
		case EInputDebugTriggerEvent::Triggered: return LOCTEXT("TETriggered", "Triggered");
		case EInputDebugTriggerEvent::Started:   return LOCTEXT("TEStarted",   "Started");
		case EInputDebugTriggerEvent::Ongoing:   return LOCTEXT("TEOngoing",   "Ongoing");
		case EInputDebugTriggerEvent::Canceled:  return LOCTEXT("TECanceled",  "Canceled");
		case EInputDebugTriggerEvent::Completed: return LOCTEXT("TECompleted", "Completed");
		case EInputDebugTriggerEvent::None:      return LOCTEXT("TENone",      "None");
		default: return FText::AsNumber(static_cast<uint8>(TriggerEvent));
	}
}

static const FHyperlinkStyle& GetYellowHyperlinkStyle()
{
	static const FHyperlinkStyle Style = []()
	{
		FHyperlinkStyle S = FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
		S.SetTextStyle(FTextBlockStyle(S.TextStyle)
			.SetColorAndOpacity(FSlateColor(FLinearColor(0.9f, 0.8f, 0.2f))));
		return S;
	}();
	return Style;
}

// Hyperlink to the asset when host navigation is available, plain text otherwise.
static TSharedRef<SWidget> MakeAssetLinkWidget(const FText& Name, const FSoftObjectPath& AssetPath,
	const FInputDebugUIExtensions& Extensions, const FHyperlinkStyle* LinkStyle, const FText& ToolTip = FText::GetEmpty())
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
				.Text(Name)
				.Style(LinkStyle)
				.ToolTipText(ToolTip)
				.OnNavigate(OnNavigate);
		}
		return SNew(SHyperlink)
			.Text(Name)
			.ToolTipText(ToolTip)
			.OnNavigate(OnNavigate);
	}
	return SNew(STextBlock)
		.Text(Name)
		.Font(FAppStyle::GetFontStyle("NormalFont"));
}

class SEnhancedInputContextHeaderRow : public SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputContextHeaderRow) {}
		SLATE_ARGUMENT(TSharedPtr<FEnhancedInputDisplayItem>, Item)
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
		Extensions = InArgs._Extensions;
		SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>::Construct(
			FSuperRowType::FArguments().Padding(FMargin(2.f, 2.f)),
			InOwnerTableView
		);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		check(Item.IsValid());

		if (ColumnName == TEXT("Priority"))
		{
			return SNew(STextBlock)
				.Text(FText::AsNumber(Item->Priority))
				.Font(FAppStyle::GetFontStyle("NormalFontBold"))
				.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.2f));
		}

		if (ColumnName == TEXT("Context"))
		{
			if (!Item->AssetPath.IsNull() && Extensions.CanNavigateToAssets())
			{
				return MakeAssetLinkWidget(Item->ContextName, Item->AssetPath, Extensions, &GetYellowHyperlinkStyle(),
					LOCTEXT("OpenIMCTooltip", "Click to open this Input Mapping Context in the asset editor"));
			}
			return SNew(STextBlock)
				.Text(Item->ContextName)
				.Font(FAppStyle::GetFontStyle("NormalFontBold"))
				.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.2f));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FEnhancedInputDisplayItem> Item;
	FInputDebugUIExtensions Extensions;
};

class SEnhancedInputRow : public SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputRow) {}
		SLATE_ARGUMENT(TSharedPtr<FEnhancedInputDisplayItem>, Item)
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
		Extensions = InArgs._Extensions;
		SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>::Construct(
			FSuperRowType::FArguments().Padding(FMargin(2.f, 1.f)),
			InOwnerTableView
		);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		check(Item.IsValid());

		// Priority and Context columns are blank for action rows
		if (ColumnName == TEXT("Priority") || ColumnName == TEXT("Context"))
		{
			return SNew(STextBlock).Text(FText::GetEmpty());
		}

		if (ColumnName == TEXT("Action"))
		{
			return MakeAssetLinkWidget(Item->ActionName, Item->AssetPath, Extensions, nullptr,
				LOCTEXT("OpenActionTooltip", "Click to open this Input Action in the asset editor"));
		}

		if (ColumnName == TEXT("Key"))
		{
			return SNew(STextBlock)
				.Text(FText::FromString(Item->BoundKey.ToString()))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f));
		}

		if (ColumnName == TEXT("State"))
		{
			TWeakPtr<FEnhancedInputDisplayItem> WeakItem = Item;
			return SNew(STextBlock)
				.Text_Lambda([WeakItem]() -> FText
				{
					if (TSharedPtr<FEnhancedInputDisplayItem> Pinned = WeakItem.Pin())
					{
						return GetTriggerEventName(Pinned->TriggerEvent);
					}
					return FText::GetEmpty();
				})
				.ColorAndOpacity_Lambda([WeakItem]() -> FSlateColor
				{
					if (TSharedPtr<FEnhancedInputDisplayItem> Pinned = WeakItem.Pin())
					{
						return GetTriggerEventColor(Pinned->TriggerEvent);
					}
					return FSlateColor(FLinearColor(0.8f, 0.8f, 0.8f));
				})
				.Font(FAppStyle::GetFontStyle("NormalFont"));
		}

		if (ColumnName == TEXT("Value"))
		{
			TWeakPtr<FEnhancedInputDisplayItem> WeakItem = Item;
			return SNew(STextBlock)
				.Text_Lambda([WeakItem]() -> FText
				{
					if (TSharedPtr<FEnhancedInputDisplayItem> Pinned = WeakItem.Pin())
					{
						return Pinned->ValueText;
					}
					return FText::GetEmpty();
				})
				.Font(FAppStyle::GetFontStyle("NormalFont"));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FEnhancedInputDisplayItem> Item;
	FInputDebugUIExtensions Extensions;
};

// Sub-row displayed directly below each IMC header showing input mode filter settings and registration tracking.
class SEnhancedInputModeInfoRow : public SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputModeInfoRow) {}
		SLATE_ARGUMENT(TSharedPtr<FEnhancedInputDisplayItem>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
		SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>::Construct(
			FSuperRowType::FArguments().Padding(FMargin(2.f, 1.f)),
			InOwnerTableView
		);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		check(Item.IsValid());

		static const FLinearColor LabelColor(0.5f, 0.5f, 0.5f);
		static const FLinearColor ValueColor(0.8f, 0.8f, 0.8f);
		static const FLinearColor PassesColor(0.2f, 0.85f, 0.2f);
		static const FLinearColor FilteredColor(0.9f, 0.55f, 0.1f);

		// Helper: small dimmed label + normal value side by side
		auto MakeLabelValue = [&](FText Label, FText Value, FLinearColor ValueCol) -> TSharedRef<SWidget>
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(LabelColor)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Value)
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(ValueCol)
				];
		};

		if (ColumnName == TEXT("Priority"))
		{
			return SNew(STextBlock).Text(FText::GetEmpty());
		}

		if (ColumnName == TEXT("Context"))
		{
			FText FilterModeText;
			switch (Item->FilterOptions)
			{
			case EInputDebugMappingContextFilterOptions::UseCustomQuery:
				FilterModeText = LOCTEXT("FilterCustom",  "Custom Query");   break;
			case EInputDebugMappingContextFilterOptions::DoNotFilter:
				FilterModeText = LOCTEXT("FilterDisabled","Don't Filter");   break;
			default:
				FilterModeText = LOCTEXT("FilterDefault", "Project Default"); break;
			}
			return MakeLabelValue(LOCTEXT("FilterLabel", "Filter:"), FilterModeText, ValueColor);
		}

		if (ColumnName == TEXT("Action"))
		{
			return MakeLabelValue(LOCTEXT("QueryLabel", "Query:"), Item->ModeQueryText, ValueColor);
		}

		if (ColumnName == TEXT("Key"))
		{
			return SNew(STextBlock).Text(FText::GetEmpty());
		}

		if (ColumnName == TEXT("State"))
		{
			// Show whether this IMC passes the current EI subsystem input mode filter.
			// Uses TAttribute lambdas so the widget survives per-snapshot structural comparisons.
			TWeakPtr<FEnhancedInputDisplayItem> WeakItem = Item;
			return SNew(STextBlock)
				.Text_Lambda([WeakItem]() -> FText
				{
					if (TSharedPtr<FEnhancedInputDisplayItem> Pinned = WeakItem.Pin())
					{
						if (Pinned->FilterOptions == EInputDebugMappingContextFilterOptions::DoNotFilter || !Pinned->bShouldApplyModeFilter)
						{
							return LOCTEXT("ModeNA", "—");
						}
						return Pinned->bPassesModeFilter
							? LOCTEXT("ModePasses",   "Passes")
							: LOCTEXT("ModeFiltered", "Filtered");
					}
					return FText::GetEmpty();
				})
				.ColorAndOpacity_Lambda([WeakItem]() -> FSlateColor
				{
					if (TSharedPtr<FEnhancedInputDisplayItem> Pinned = WeakItem.Pin())
					{
						if (Pinned->FilterOptions == EInputDebugMappingContextFilterOptions::DoNotFilter || !Pinned->bShouldApplyModeFilter)
						{
							return FSlateColor(LabelColor);
						}
						return FSlateColor(Pinned->bPassesModeFilter ? PassesColor : FilteredColor);
					}
					return FSlateColor(LabelColor);
				})
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.ToolTipText(LOCTEXT("ModeFilterTooltip", "Whether this IMC passes the current Enhanced Input subsystem input mode filter"));
		}

		if (ColumnName == TEXT("Value"))
		{
			FText RegText = (Item->RegTrackingMode == EInputDebugRegistrationTrackingMode::CountRegistrations)
				? LOCTEXT("RegCount",     "Count Regs")
				: LOCTEXT("RegUntracked", "Untracked");
			return MakeLabelValue(LOCTEXT("RegLabel", "Reg:"), RegText, ValueColor);
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FEnhancedInputDisplayItem> Item;
};

void SEnhancedInputTab::Construct(const FArguments& InArgs)
{
	Extensions = InArgs._Extensions;

	SetCanTick(false);

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		+ SHeaderRow::Column("Priority")
		.DefaultLabel(LOCTEXT("ColPriority", "Priority"))
		.ManualWidth(EnhancedInputTab::PriorityColumnWidth)

		+ SHeaderRow::Column("Context")
		.DefaultLabel(LOCTEXT("ColContext", "Context"))
		.ManualWidth(EnhancedInputTab::ContextColumnWidth)

		+ SHeaderRow::Column("Action")
		.DefaultLabel(LOCTEXT("ColAction", "Action"))
		.ManualWidth(EnhancedInputTab::ActionColumnWidth)

		+ SHeaderRow::Column("Key")
		.DefaultLabel(LOCTEXT("ColKey", "Key"))
		.ManualWidth(EnhancedInputTab::KeyColumnWidth)
		.OnGetMenuContent(FOnGetContent::CreateSP(this, &SEnhancedInputTab::MakeKeyFilterMenuContent))

		+ SHeaderRow::Column("State")
		.DefaultLabel(LOCTEXT("ColState", "Trigger State"))
		.ManualWidth(EnhancedInputTab::StateColumnWidth)

		+ SHeaderRow::Column("Value")
		.DefaultLabel(LOCTEXT("ColValue", "Value"))
		.ManualWidth(EnhancedInputTab::ValueColumnWidth);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 8.f, 8.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Header", "Active Mapping Contexts (highest priority first)"))
			.Font(FAppStyle::GetFontStyle("HeadingExtraSmall"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SExpandableArea)
			.AreaTitle(LOCTEXT("ContextFiltersTitle", "Context Filters"))
			.InitiallyCollapsed(false)
			.BodyContent()
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 4.f, 4.f, 0.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]()
					{
						return bOnlyShowContextsPassingModeFilter ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
					{
						bOnlyShowContextsPassingModeFilter = (State == ECheckBoxState::Checked);
						RebuildDisplayItems();
					})
					.ToolTipText(LOCTEXT("OnlyPassingModeFilterTooltip",
						"Hide mapping contexts that are filtered out by the current input mode gameplay tag query. Contexts that do not apply mode filtering are always active and stay visible."))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("OnlyPassingModeFilter", "Only show contexts passing the input mode filter"))
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(FilterTagsContainer, SBox)
					.Padding(FMargin(4.f, 4.f))
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SExpandableArea)
			.AreaTitle(LOCTEXT("ActionFiltersTitle", "Action Filters"))
			.InitiallyCollapsed(false)
			.BodyContent()
			[
				SAssignNew(ActionFilterTagsContainer, SBox)
				.Padding(FMargin(4.f, 4.f))
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SExpandableArea)
			.AreaTitle(LOCTEXT("KeyProfilesTitle", "Mappable Key Profiles"))
			.InitiallyCollapsed(false)
			.BodyContent()
			[
				SNew(SVerticalBox)

				// Active profile display
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 4.f, 4.f, 2.f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ActiveProfileLabel", "Active Profile:"))
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text_Lambda([this]() -> FText
						{
							if (!Session.IsValid()) { return LOCTEXT("NoSession", "(not connected)"); }
							const FInputDebugKeyProfileInfo& Profile = Session->GetEnhancedInput().KeyProfile;
							if (!Profile.bUserSettingsAvailable) { return LOCTEXT("NoSettings", "(no user settings)"); }
							return FText::FromString(Profile.ActiveProfileId);
						})
						.ColorAndOpacity(FLinearColor(0.2f, 0.9f, 0.2f))
					]
				]

				// Profile ID text entry
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 2.f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ProfileIdLabel", "Profile ID:"))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SAssignNew(ProfileIdInput, SEditableTextBox)
						.HintText(LOCTEXT("ProfileIdHint", "Enter profile identifier..."))
					]
				]

				// Action buttons
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 2.f, 4.f, 4.f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.Text(LOCTEXT("SetProfileBtn", "Set Mapping Profile"))
						.IsEnabled_Lambda([this]() { return Session.IsValid(); })
						.OnClicked_Lambda([this]() -> FReply
						{
							if (Session.IsValid() && ProfileIdInput.IsValid())
							{
								const FString ProfileId = ProfileIdInput->GetText().ToString();
								if (!ProfileId.IsEmpty())
								{
									Session->SetKeyProfile(Session->GetTargetPlayerController(), ProfileId, /*bResetToDefault*/ false);
								}
							}
							return FReply::Handled();
						})
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("ResetProfileBtn", "Reset to Default"))
						.IsEnabled_Lambda([this]() { return Session.IsValid(); })
						.OnClicked_Lambda([this]() -> FReply
						{
							if (Session.IsValid())
							{
								Session->SetKeyProfile(Session->GetTargetPlayerController(), FString(), /*bResetToDefault*/ true);
							}
							return FReply::Handled();
						})
					]
				]
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SAssignNew(ListView, SListView<TSharedPtr<FEnhancedInputDisplayItem>>)
				.ListItemsSource(&DisplayItems)
				.OnGenerateRow(this, &SEnhancedInputTab::OnGenerateRow)
				.HeaderRow(HeaderRow)
				.SelectionMode(ESelectionMode::Single)
				.OnSelectionChanged_Lambda([this](TSharedPtr<FEnhancedInputDisplayItem> Item, ESelectInfo::Type)
				{
					SelectedItem = Item;
					RebuildDetails();
				})
			]

			// Shown when all rows are hidden by the active filters.
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]() -> EVisibility
				{
					if (!DisplayItems.IsEmpty())
					{
						return EVisibility::Collapsed;
					}
					const bool bAnyContextFilter = FilterContexts.ContainsByPredicate(
						[](const TSharedPtr<FString>& Name) { return Name.IsValid() && !Name->IsEmpty(); });
					const bool bAnyActionFilter = FilterActions.ContainsByPredicate(
						[](const TSharedPtr<FString>& Name) { return Name.IsValid() && !Name->IsEmpty(); });
					const bool bAnyKeyTypeFilter = !bShowKeyboardKeys || !bShowGamepadKeys || !bShowTouchKeys;
					return (bAnyContextFilter || bAnyActionFilter || bAnyKeyTypeFilter || bOnlyShowContextsPassingModeFilter)
						? EVisibility::HitTestInvisible
						: EVisibility::Collapsed;
				})
				.Text(LOCTEXT("AllFilteredOut", "All mappings are hidden by the active filters."))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			]
		]

		+ SVerticalBox::Slot()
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
		]
	];

	RebuildFilterTagsWidget();
	RebuildActionFilterTagsWidget();
	RebuildDetails();
}

SEnhancedInputTab::~SEnhancedInputTab()
{
	SetSession(nullptr);
}

void SEnhancedInputTab::SetSession(TSharedPtr<IInputDebugSession> InSession)
{
	if (Session.IsValid())
	{
		Session->OnEnhancedInputChanged().Remove(EnhancedInputChangedHandle);
		EnhancedInputChangedHandle.Reset();
	}

	Session = InSession;

	if (Session.IsValid())
	{
		EnhancedInputChangedHandle = Session->OnEnhancedInputChanged().AddSP(this, &SEnhancedInputTab::OnEnhancedInputChanged);
	}

	OnEnhancedInputChanged();
}

void SEnhancedInputTab::OnEnhancedInputChanged()
{
	// Refresh the name lists feeding the filter pickers.
	KnownContextNames.Reset();
	KnownActionNames.Reset();
	if (Session.IsValid())
	{
		const FPlayerInputDebuggerEnhancedInputSnapshot& Snapshot = Session->GetEnhancedInput();
		for (const FInputDebugMappingContextRow& Context : Snapshot.Contexts)
		{
			KnownContextNames.Add(MakeShared<FString>(Context.ContextName));
		}
		TSet<FString> SeenActions;
		for (const FInputDebugActionRow& Action : Snapshot.Actions)
		{
			bool bAlreadySeen = false;
			SeenActions.Add(Action.ActionName, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				KnownActionNames.Add(MakeShared<FString>(Action.ActionName));
			}
		}
	}

	RebuildDisplayItems();
}

TArray<TSharedPtr<FString>>* SEnhancedInputTab::GetKnownContextNames()
{
	return &KnownContextNames;
}

TArray<TSharedPtr<FString>>* SEnhancedInputTab::GetKnownActionNames()
{
	return &KnownActionNames;
}

void SEnhancedInputTab::RemoveFilterContext(int32 Index)
{
	if (FilterContexts.IsValidIndex(Index))
	{
		FilterContexts.RemoveAt(Index);
		RebuildFilterTagsWidget();
		RebuildDisplayItems();
	}
}

void SEnhancedInputTab::RemoveFilterAction(int32 Index)
{
	if (FilterActions.IsValidIndex(Index))
	{
		FilterActions.RemoveAt(Index);
		RebuildActionFilterTagsWidget();
		RebuildDisplayItems();
	}
}

TSharedRef<SWidget> SEnhancedInputTab::MakeKeyFilterMenuContent()
{
	// Called by the Key column header caret to produce the filter dropdown.
	// Uses IsChecked_Lambda so each open reads the current state from this widget.
	return SNew(SBox)
		.Padding(FMargin(4.f, 2.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return bShowKeyboardKeys ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowKeyboardKeys = (State == ECheckBoxState::Checked);
					RebuildDisplayItems();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ShowKeyboard", "Keyboard"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return bShowGamepadKeys ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowGamepadKeys = (State == ECheckBoxState::Checked);
					RebuildDisplayItems();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ShowGamepad", "Gamepad"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]()
				{
					return bShowTouchKeys ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowTouchKeys = (State == ECheckBoxState::Checked);
					RebuildDisplayItems();
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ShowTouch", "Touch"))
				]
			]
		];
}

// Builds the shared "list of name-picker rows" UI used by both filter sections.
static TSharedRef<SWidget> BuildNameFilterListWidget(
	TArray<TSharedPtr<FString>>& Filters,
	TArray<TSharedPtr<FString>>* Options,
	const FText& NoFilterText,
	const FText& ActiveFilterFormat,
	const FText& AddTooltip,
	const FText& RemoveTooltip,
	TFunction<void()> OnChanged,
	TFunction<void(int32)> OnRemoveAt)
{
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);

	const int32 ValidCount = Filters.FilterByPredicate(
		[](const TSharedPtr<FString>& Name) { return Name.IsValid() && !Name->IsEmpty(); }).Num();

	// Header row: status hint + "+" add-slot button
	Content->AddSlot()
	.AutoHeight()
	.Padding(0.f, 0.f, 0.f, 4.f)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(ValidCount == 0
				? NoFilterText
				: FText::Format(ActiveFilterFormat, FText::AsNumber(ValidCount)))
			.ColorAndOpacity(ValidCount == 0
				? FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f))
				: FSlateColor(FSlateColor::UseForeground()))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(AddTooltip)
			.OnClicked_Lambda([&Filters, OnChanged]() -> FReply
			{
				Filters.Add(nullptr);
				OnChanged();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Plus"))
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
		]
	];

	// One name-picker row per filter slot.
	for (int32 i = 0; i < Filters.Num(); ++i)
	{
		const int32 CapturedIndex = i;

		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 1.f)
		[
			SNew(SHorizontalBox)

			// Array index badge
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(i))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				.MinDesiredWidth(18.f)
			]

			// Name picker fed from the latest snapshot.
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SComboBox<TSharedPtr<FString>>)
				.OptionsSource(Options)
				.InitiallySelectedItem(Filters[CapturedIndex])
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> Name) -> TSharedRef<SWidget>
				{
					return SNew(STextBlock)
						.Text(Name.IsValid() ? FText::FromString(*Name) : FText::GetEmpty())
						.Margin(FMargin(4.f, 2.f));
				})
				.OnSelectionChanged_Lambda([&Filters, CapturedIndex, OnChanged](TSharedPtr<FString> Name, ESelectInfo::Type)
				{
					if (Filters.IsValidIndex(CapturedIndex))
					{
						Filters[CapturedIndex] = Name;
						OnChanged();
					}
				})
				[
					SNew(STextBlock)
					.Text_Lambda([&Filters, CapturedIndex]() -> FText
					{
						if (Filters.IsValidIndex(CapturedIndex) && Filters[CapturedIndex].IsValid())
						{
							return FText::FromString(*Filters[CapturedIndex]);
						}
						return NSLOCTEXT("SEnhancedInputTab", "PickName", "(pick...)");
					})
				]
			]

			// Delete-slot button
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(RemoveTooltip)
				.OnClicked_Lambda([CapturedIndex, OnRemoveAt]() -> FReply
				{
					OnRemoveAt(CapturedIndex);
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Delete"))
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
				]
			]
		];
	}

	return Content;
}

void SEnhancedInputTab::RebuildFilterTagsWidget()
{
	FilterTagsContainer->SetContent(BuildNameFilterListWidget(
		FilterContexts,
		GetKnownContextNames(),
		LOCTEXT("FilterNone", "No filter active — showing all contexts"),
		LOCTEXT("FilterActive", "Filtering to {0} context(s)"),
		LOCTEXT("AddFilterTooltip", "Add a context filter slot"),
		LOCTEXT("RemoveFilterTooltip", "Remove this filter slot"),
		[this]() { RebuildFilterTagsWidget(); RebuildDisplayItems(); },
		[this](int32 Index) { RemoveFilterContext(Index); }));
}

void SEnhancedInputTab::RebuildActionFilterTagsWidget()
{
	ActionFilterTagsContainer->SetContent(BuildNameFilterListWidget(
		FilterActions,
		GetKnownActionNames(),
		LOCTEXT("ActionFilterNone", "No filter active — showing all actions"),
		LOCTEXT("ActionFilterActive", "Filtering to {0} action(s)"),
		LOCTEXT("AddActionFilterTooltip", "Add an action filter slot"),
		LOCTEXT("RemoveActionFilterTooltip", "Remove this filter slot"),
		[this]() { RebuildActionFilterTagsWidget(); RebuildDisplayItems(); },
		[this](int32 Index) { RemoveFilterAction(Index); }));
}

void SEnhancedInputTab::RebuildDisplayItems()
{
	// Build candidate items into a local array first.
	TArray<TSharedPtr<FEnhancedInputDisplayItem>> NewItems;

	if (Session.IsValid())
	{
		const FPlayerInputDebuggerEnhancedInputSnapshot& Snapshot = Session->GetEnhancedInput();

		const bool bHasContextFilter = FilterContexts.ContainsByPredicate(
			[](const TSharedPtr<FString>& Name) { return Name.IsValid() && !Name->IsEmpty(); });
		const bool bHasActionFilter = FilterActions.ContainsByPredicate(
			[](const TSharedPtr<FString>& Name) { return Name.IsValid() && !Name->IsEmpty(); });

		for (int32 ContextIndex = 0; ContextIndex < Snapshot.Contexts.Num(); ++ContextIndex)
		{
			const FInputDebugMappingContextRow& Context = Snapshot.Contexts[ContextIndex];

			if (bHasContextFilter && !FilterContexts.ContainsByPredicate(
				[&Context](const TSharedPtr<FString>& Name) { return Name.IsValid() && *Name == Context.ContextName; }))
			{
				continue;
			}

			// DoNotFilter contexts and contexts with global mode filtering disabled are always
			// active, so only hide contexts the input mode query actively rejects.
			if (bOnlyShowContextsPassingModeFilter && Context.bShouldApplyModeFilter && !Context.bPassesModeFilter)
			{
				continue;
			}

			// Context header row
			TSharedPtr<FEnhancedInputDisplayItem> Header = MakeShared<FEnhancedInputDisplayItem>();
			Header->bIsHeader = true;
			Header->ContextName = FText::FromString(Context.ContextName);
			Header->Priority = Context.Priority;
			Header->AssetPath = Context.ContextAssetPath;
			NewItems.Add(MoveTemp(Header));

			// Input mode info row
			{
				TSharedPtr<FEnhancedInputDisplayItem> InfoRow = MakeShared<FEnhancedInputDisplayItem>();
				InfoRow->bIsInputModeInfo = true;
				InfoRow->AssetPath = Context.ContextAssetPath;
				InfoRow->FilterOptions = Context.FilterOptions;
				InfoRow->RegTrackingMode = Context.RegTrackingMode;
				InfoRow->ModeQueryText = Context.ModeQueryText.IsEmpty()
					? LOCTEXT("ModeQueryNone", "—")
					: FText::FromString(Context.ModeQueryText);
				InfoRow->bShouldApplyModeFilter = Context.bShouldApplyModeFilter;
				InfoRow->bPassesModeFilter = Context.bPassesModeFilter;
				NewItems.Add(MoveTemp(InfoRow));
			}

			// Action mapping rows (pre-sorted by name per context on the capture side)
			for (const FInputDebugActionRow& Action : Snapshot.Actions)
			{
				if (Action.OwningContextIndex != ContextIndex)
				{
					continue;
				}

				if (bHasActionFilter && !FilterActions.ContainsByPredicate(
					[&Action](const TSharedPtr<FString>& Name) { return Name.IsValid() && *Name == Action.ActionName; }))
				{
					continue;
				}

				// Apply key type filter.
				{
					const bool bIsGamepadKey  = Action.BoundKey.IsGamepadKey();
					const bool bIsTouchKey    = Action.BoundKey.IsTouch();
					const bool bIsKeyboardKey = !bIsGamepadKey && !bIsTouchKey;
					if ((bIsGamepadKey  && !bShowGamepadKeys)  ||
						(bIsTouchKey    && !bShowTouchKeys)    ||
						(bIsKeyboardKey && !bShowKeyboardKeys))
					{
						continue;
					}
				}

				TSharedPtr<FEnhancedInputDisplayItem> Row = MakeShared<FEnhancedInputDisplayItem>();
				Row->bIsHeader = false;
				Row->ActionName = FText::FromString(Action.ActionName);
				Row->BoundKey = Action.BoundKey;
				Row->AssetPath = Action.ActionAssetPath;
				Row->TriggerEvent = Action.TriggerEvent;
				Row->ValueText = Action.ValueText.IsEmpty() ? LOCTEXT("NoValue", "-") : FText::FromString(Action.ValueText);
				NewItems.Add(MoveTemp(Row));
			}
		}
	}

	// Structural comparison: only rebuild the widget tree (RequestListRefresh) when the set of
	// IMCs, actions, or their structural fields changes. If only live values changed
	// (trigger state, current value, filter pass status), update the existing items in-place —
	// the row widgets read those via TAttribute lambdas and will repaint automatically.
	// This keeps the SHyperlink widgets alive so click events can actually fire.
	bool bStructureChanged = (NewItems.Num() != DisplayItems.Num());
	if (!bStructureChanged)
	{
		for (int32 i = 0; i < NewItems.Num() && !bStructureChanged; ++i)
		{
			const FEnhancedInputDisplayItem& N = *NewItems[i];
			const FEnhancedInputDisplayItem& D = *DisplayItems[i];
			bStructureChanged =
				N.bIsHeader              != D.bIsHeader              ||
				N.bIsInputModeInfo       != D.bIsInputModeInfo       ||
				N.Priority               != D.Priority               ||
				N.BoundKey               != D.BoundKey               ||
				N.FilterOptions          != D.FilterOptions          ||
				N.RegTrackingMode        != D.RegTrackingMode        ||
				N.AssetPath              != D.AssetPath              ||
				N.ContextName.ToString() != D.ContextName.ToString() ||
				N.ActionName.ToString()  != D.ActionName.ToString()  ||
				N.ModeQueryText.ToString() != D.ModeQueryText.ToString();
		}
	}

	if (bStructureChanged)
	{
		DisplayItems = MoveTemp(NewItems);
		ListView->RequestListRefresh();
	}
	else
	{
		// Patch live fields in-place; TAttribute lambdas in the row widgets will repaint.
		for (int32 i = 0; i < NewItems.Num(); ++i)
		{
			DisplayItems[i]->TriggerEvent           = NewItems[i]->TriggerEvent;
			DisplayItems[i]->ValueText              = NewItems[i]->ValueText;
			DisplayItems[i]->bShouldApplyModeFilter = NewItems[i]->bShouldApplyModeFilter;
			DisplayItems[i]->bPassesModeFilter      = NewItems[i]->bPassesModeFilter;
		}
		// No RequestListRefresh — existing row widgets survive, hyperlinks remain clickable.
	}
}

TSharedRef<ITableRow> SEnhancedInputTab::OnGenerateRow(TSharedPtr<FEnhancedInputDisplayItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (Item->bIsHeader)
	{
		return SNew(SEnhancedInputContextHeaderRow, OwnerTable)
			.Item(Item)
			.Extensions(Extensions);
	}

	if (Item->bIsInputModeInfo)
	{
		return SNew(SEnhancedInputModeInfoRow, OwnerTable)
			.Item(Item);
	}

	return SNew(SEnhancedInputRow, OwnerTable)
		.Item(Item)
		.Extensions(Extensions);
}

void SEnhancedInputTab::RebuildDetails()
{
	if (!DetailsBox.IsValid()) { return; }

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

	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox);

	auto MakeRow = [](FText Label, TSharedRef<SWidget> Value) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.MinDesiredWidth(160.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				Value
			];
	};

	auto AddRow = [&](FText Label, TSharedRef<SWidget> Value)
	{
		ScrollBox->AddSlot().Padding(FMargin(8.f, 3.f))[ MakeRow(MoveTemp(Label), Value) ];
	};

	auto AddTextRow = [&](FText Label, FText Value, FLinearColor Color = FLinearColor(0.9f, 0.9f, 0.9f))
	{
		AddRow(MoveTemp(Label), SNew(STextBlock).Text(MoveTemp(Value)).ColorAndOpacity(Color));
	};

	if (SelectedItem->bIsHeader || SelectedItem->bIsInputModeInfo)
	{
		const FText DisplayName = SelectedItem->bIsHeader ? SelectedItem->ContextName : LOCTEXT("InfoRowContext", "(mode info)");
		AddRow(LOCTEXT("DetailIMCName", "Context:"),
			MakeAssetLinkWidget(DisplayName, SelectedItem->AssetPath, Extensions, &GetYellowHyperlinkStyle()));

		if (!SelectedItem->AssetPath.IsNull())
		{
			AddTextRow(LOCTEXT("DetailIMCPath", "Full Path:"),
				FText::FromString(SelectedItem->AssetPath.ToString()),
				FLinearColor(0.5f, 0.5f, 0.5f));
		}

		if (SelectedItem->bIsHeader)
		{
			AddTextRow(LOCTEXT("DetailIMCPriority", "Priority:"), FText::AsNumber(SelectedItem->Priority));
		}

		if (SelectedItem->bIsInputModeInfo)
		{
			FText FilterText;
			switch (SelectedItem->FilterOptions)
			{
			case EInputDebugMappingContextFilterOptions::UseCustomQuery:
				FilterText = LOCTEXT("FilterCustom",   "Custom Query");    break;
			case EInputDebugMappingContextFilterOptions::DoNotFilter:
				FilterText = LOCTEXT("FilterDisabled", "Don't Filter");    break;
			default:
				FilterText = LOCTEXT("FilterDefault",  "Project Default"); break;
			}
			AddTextRow(LOCTEXT("DetailFilterMode", "Filter Mode:"), FilterText);
			AddTextRow(LOCTEXT("DetailModeQuery", "Mode Query:"), SelectedItem->ModeQueryText, FLinearColor(0.7f, 0.7f, 0.7f));

			if (SelectedItem->bShouldApplyModeFilter)
			{
				AddTextRow(LOCTEXT("DetailPassesFilter", "Passes Filter:"),
					SelectedItem->bPassesModeFilter ? LOCTEXT("PassesYes", "Yes") : LOCTEXT("PassesNo", "No"),
					SelectedItem->bPassesModeFilter ? FLinearColor(0.2f, 0.85f, 0.2f) : FLinearColor(0.9f, 0.55f, 0.1f));
			}
			else
			{
				AddTextRow(LOCTEXT("DetailPassesFilter", "Passes Filter:"),
					LOCTEXT("PassesNA", "—"), FLinearColor(0.5f, 0.5f, 0.5f));
			}

			AddTextRow(LOCTEXT("DetailRegTracking", "Reg Tracking:"),
				SelectedItem->RegTrackingMode == EInputDebugRegistrationTrackingMode::CountRegistrations
					? LOCTEXT("CountRegistrations", "Count Registrations")
					: LOCTEXT("RegUntracked", "Untracked"));
		}
	}
	else
	{
		// Action row details
		AddRow(LOCTEXT("DetailActionName", "Action:"),
			MakeAssetLinkWidget(SelectedItem->ActionName, SelectedItem->AssetPath, Extensions, &GetYellowHyperlinkStyle()));

		if (!SelectedItem->AssetPath.IsNull())
		{
			AddTextRow(LOCTEXT("DetailActionPath", "Full Path:"),
				FText::FromString(SelectedItem->AssetPath.ToString()),
				FLinearColor(0.5f, 0.5f, 0.5f));
		}

		AddTextRow(LOCTEXT("DetailBoundKey", "Bound Key:"),
			FText::FromString(SelectedItem->BoundKey.ToString()),
			FLinearColor(0.7f, 0.7f, 0.7f));

		AddRow(LOCTEXT("DetailTriggerState", "Trigger State:"),
			SNew(STextBlock)
			.Text(GetTriggerEventName(SelectedItem->TriggerEvent))
			.ColorAndOpacity(GetTriggerEventColor(SelectedItem->TriggerEvent)));

		AddTextRow(LOCTEXT("DetailCurrentValue", "Current Value:"), SelectedItem->ValueText);
	}

	DetailsBox->SetContent(ScrollBox);
}

#undef LOCTEXT_NAMESPACE
