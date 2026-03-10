// Copyright Epic Games, Inc. All Rights Reserved.

#include "SEnhancedInputTab.h"

#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "UObject/UObjectIterator.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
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

SEnhancedInputTab::~SEnhancedInputTab()
{
}

void SEnhancedInputTab::SetPlayerController(APlayerController* PC)
{
	WeakPC = PC;
}

static FSlateColor GetTriggerEventColor(uint8 Ordinal)
{
	// None=0, Triggered=1, Started=2, Ongoing=3, Canceled=4, Completed=5
	switch (Ordinal)
	{
		case 1: return FLinearColor(0.2f, 0.9f, 0.2f);  // Triggered - green
		case 2: return FLinearColor(0.2f, 0.8f, 0.9f);  // Started   - cyan
		case 3: return FLinearColor(0.9f, 0.9f, 0.2f);  // Ongoing   - yellow
		case 4: return FLinearColor(0.9f, 0.2f, 0.2f);  // Canceled  - red
		case 5: return FLinearColor(0.5f, 0.5f, 0.5f);  // Completed - gray
		default: return FLinearColor(0.8f, 0.8f, 0.8f); // None      - dim white
	}
}

class SEnhancedInputContextHeaderRow : public SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputContextHeaderRow) {}
		SLATE_ARGUMENT(TSharedPtr<FEnhancedInputDisplayItem>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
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
				.Font(FAppStyle::GetFontStyle("BoldFont"))
				.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.2f));
		}

		if (ColumnName == TEXT("Context"))
		{
			return SNew(STextBlock)
				.Text(Item->ContextName)
				.Font(FAppStyle::GetFontStyle("BoldFont"))
				.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.2f));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FEnhancedInputDisplayItem> Item;
};

class SEnhancedInputRow : public SMultiColumnTableRow<TSharedPtr<FEnhancedInputDisplayItem>>
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputRow) {}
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

		static const TArray<FText> TriggerEventNames =
		{
			LOCTEXT("TENone",      "None"),
			LOCTEXT("TETriggered", "Triggered"),
			LOCTEXT("TEStarted",   "Started"),
			LOCTEXT("TEOngoing",   "Ongoing"),
			LOCTEXT("TECanceled",  "Canceled"),
			LOCTEXT("TECompleted", "Completed"),
		};

		const FText StateName = TriggerEventNames.IsValidIndex(Item->TriggerEventOrdinal)
			? TriggerEventNames[Item->TriggerEventOrdinal]
			: FText::AsNumber(Item->TriggerEventOrdinal);

		// Priority and Context columns are blank for action rows
		if (ColumnName == TEXT("Priority") || ColumnName == TEXT("Context"))
		{
			return SNew(STextBlock).Text(FText::GetEmpty());
		}

		if (ColumnName == TEXT("Action"))
		{
			return SNew(STextBlock)
				.Text(Item->ActionName)
				.Font(FAppStyle::GetFontStyle("NormalFont"));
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
			return SNew(STextBlock)
				.Text(StateName)
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(GetTriggerEventColor(Item->TriggerEventOrdinal));
		}

		if (ColumnName == TEXT("Value"))
		{
			return SNew(STextBlock)
				.Text(Item->ValueText)
				.Font(FAppStyle::GetFontStyle("NormalFont"));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FEnhancedInputDisplayItem> Item;
};

void SEnhancedInputTab::Construct(const FArguments& InArgs)
{
	SetPlayerController(InArgs._PlayerController.Get());

	SetCanTick(true);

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
				SAssignNew(FilterTagsContainer, SBox)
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
							APlayerController* PC = WeakPC.Get();
							if (!PC) { return LOCTEXT("NoPC", "(no player controller)"); }
							ULocalPlayer* LP = PC->GetLocalPlayer();
							if (!LP) { return LOCTEXT("NoLP", "(no local player)"); }
							UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
							if (!EIS) { return LOCTEXT("NoEIS", "(no EIS)"); }
							UEnhancedInputUserSettings* Settings = EIS->GetUserSettings();
							if (!Settings) { return LOCTEXT("NoSettings", "(no user settings)"); }
							return FText::FromString(Settings->GetActiveKeyProfileId());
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
						.OnClicked_Lambda([this]() -> FReply
						{
							if (!ProfileIdInput.IsValid()) { return FReply::Handled(); }
							const FString ProfileId = ProfileIdInput->GetText().ToString();
							if (ProfileId.IsEmpty()) { return FReply::Handled(); }
							APlayerController* PC = WeakPC.Get();
							if (!PC) { return FReply::Handled(); }
							ULocalPlayer* LP = PC->GetLocalPlayer();
							if (!LP) { return FReply::Handled(); }
							UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
							if (!EIS) { return FReply::Handled(); }
							UEnhancedInputUserSettings* Settings = EIS->GetUserSettings();
							if (!Settings) { return FReply::Handled(); }
							Settings->SetActiveKeyProfile(ProfileId);
							return FReply::Handled();
						})
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("ResetProfileBtn", "Reset to Default"))
						.OnClicked_Lambda([this]() -> FReply
						{
							APlayerController* PC = WeakPC.Get();
							if (!PC) { return FReply::Handled(); }
							ULocalPlayer* LP = PC->GetLocalPlayer();
							if (!LP) { return FReply::Handled(); }
							UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
							if (!EIS) { return FReply::Handled(); }
							UEnhancedInputUserSettings* Settings = EIS->GetUserSettings();
							if (!Settings) { return FReply::Handled(); }
							Settings->SetKeyProfileToDefault();
							return FReply::Handled();
						})
					]
				]
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FEnhancedInputDisplayItem>>)
			.ListItemsSource(&DisplayItems)
			.OnGenerateRow(this, &SEnhancedInputTab::OnGenerateRow)
			.HeaderRow(HeaderRow)
			.SelectionMode(ESelectionMode::None)
		]
	];

	RebuildFilterTagsWidget();
}

void SEnhancedInputTab::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	RebuildDisplayItems();
}

void SEnhancedInputTab::RemoveFilterContext(int32 Index)
{
	if (FilterContexts.IsValidIndex(Index))
	{
		FilterContexts.RemoveAt(Index);
		RebuildFilterTagsWidget();
	}
}

void SEnhancedInputTab::RebuildFilterTagsWidget()
{
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);

	// Count valid (non-null) filter entries for the hint text.
	const int32 ValidCount = FilterContexts.FilterByPredicate(
		[](const TWeakObjectPtr<UInputMappingContext>& W) { return W.IsValid(); }).Num();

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
				? LOCTEXT("FilterNone", "No filter active — showing all contexts")
				: FText::Format(LOCTEXT("FilterActive", "Filtering to {0} context(s)"), FText::AsNumber(ValidCount)))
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
			.ToolTipText(LOCTEXT("AddFilterTooltip", "Add a context filter slot"))
			.OnClicked_Lambda([this]() -> FReply
			{
				FilterContexts.Add(nullptr);
				RebuildFilterTagsWidget();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Plus"))
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
		]
	];

	// One asset-picker row per filter slot (matches Details panel TArray<UInputMappingContext*> style).
	for (int32 i = 0; i < FilterContexts.Num(); ++i)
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

			// UE property-style asset picker
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UInputMappingContext::StaticClass())
				.ObjectPath(TAttribute<FString>::CreateLambda([this, CapturedIndex]() -> FString
				{
					if (FilterContexts.IsValidIndex(CapturedIndex))
					{
						if (const UInputMappingContext* IMC = FilterContexts[CapturedIndex].Get())
						{
							return IMC->GetPathName();
						}
					}
					return FString();
				}))
				.OnObjectChanged(FOnSetObject::CreateLambda([this, CapturedIndex](const FAssetData& AssetData)
				{
					if (FilterContexts.IsValidIndex(CapturedIndex))
					{
						FilterContexts[CapturedIndex] = Cast<UInputMappingContext>(AssetData.GetAsset());
						RebuildFilterTagsWidget();
					}
				}))
				.AllowClear(true)
				.DisplayUseSelected(true)
				.DisplayBrowse(true)
			]

			// Delete-slot button
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("RemoveFilterTooltip", "Remove this filter slot"))
				.OnClicked_Lambda([this, CapturedIndex]() -> FReply
				{
					RemoveFilterContext(CapturedIndex);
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

	FilterTagsContainer->SetContent(Content);
}

void SEnhancedInputTab::RebuildDisplayItems()
{
	DisplayItems.Empty();

	APlayerController* PC = WeakPC.Get();
	if (!PC)
	{
		ListView->RequestListRefresh();
		return;
	}

	ULocalPlayer* LP = PC->GetLocalPlayer();
	if (!LP)
	{
		ListView->RequestListRefresh();
		return;
	}

	UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!EIS)
	{
		ListView->RequestListRefresh();
		return;
	}

	UEnhancedPlayerInput* PlayerInput = EIS->GetPlayerInput();
	if (!PlayerInput)
	{
		ListView->RequestListRefresh();
		return;
	}

	// Collect and sort contexts by priority (highest first).
	TArray<TPair<const UInputMappingContext*, int32>> SortedContexts;
	for (TObjectIterator<UInputMappingContext> ContextIt; ContextIt; ++ContextIt)
	{
		const UInputMappingContext* IMC = *ContextIt;
		int32 Priority = -1;
		if (IMC && EIS->HasMappingContext(IMC, Priority))
		{
			SortedContexts.Emplace(IMC, Priority);
		}
	}
	SortedContexts.Sort([](const TPair<const UInputMappingContext*, int32>& A,
	                       const TPair<const UInputMappingContext*, int32>& B)
	{
		return A.Value > B.Value;
	});

	for (const TPair<const UInputMappingContext*, int32>& ContextPair : SortedContexts)
	{
		const UInputMappingContext* IMC = ContextPair.Key;
		const int32 Priority = ContextPair.Value;

		// Apply context filter: only active when at least one slot holds a valid IMC.
		// Null/unset slots are ignored so partially-filled filter lists don't hide everything.
		const bool bHasValidFilter = FilterContexts.ContainsByPredicate(
			[](const TWeakObjectPtr<UInputMappingContext>& W) { return W.IsValid(); });
		if (bHasValidFilter)
		{
			const bool bPassesFilter = FilterContexts.ContainsByPredicate(
				[IMC](const TWeakObjectPtr<UInputMappingContext>& W) { return W.Get() == IMC; });
			if (!bPassesFilter)
			{
				continue;
			}
		}

		// Context header row
		TSharedPtr<FEnhancedInputDisplayItem> Header = MakeShared<FEnhancedInputDisplayItem>();
		Header->bIsHeader = true;
		Header->ContextName = FText::FromString(IMC->GetName());
		Header->Priority = Priority;
		DisplayItems.Add(MoveTemp(Header));

		// One row per key mapping — collect into a local array so we can sort before committing.
		TArray<TSharedPtr<FEnhancedInputDisplayItem>> ContextRows;
		for (const FEnhancedActionKeyMapping& Mapping : IMC->GetMappings())
		{
			if (!Mapping.Action || Mapping.bShouldBeIgnored)
			{
				continue;
			}

			const FInputActionInstance* Instance = PlayerInput->FindActionInstanceData(Mapping.Action);

			TSharedPtr<FEnhancedInputDisplayItem> Row = MakeShared<FEnhancedInputDisplayItem>();
			Row->bIsHeader = false;
			Row->ActionName = FText::FromString(Mapping.Action->GetName());
			Row->BoundKey = Mapping.Key;

			if (Instance)
			{
				Row->TriggerEventOrdinal = static_cast<uint8>(Instance->GetTriggerEvent());
				Row->ValueText = FText::FromString(Instance->GetValue().ToString());
			}
			else
			{
				Row->TriggerEventOrdinal = 0; // ETriggerEvent::None
				Row->ValueText = LOCTEXT("NoValue", "-");
			}

			ContextRows.Add(MoveTemp(Row));
		}

		// Sort by action name so all mappings for the same action are adjacent.
		ContextRows.Sort([](const TSharedPtr<FEnhancedInputDisplayItem>& A, const TSharedPtr<FEnhancedInputDisplayItem>& B)
		{
			return A->ActionName.CompareTo(B->ActionName) < 0;
		});

		for (TSharedPtr<FEnhancedInputDisplayItem>& Row : ContextRows)
		{
			DisplayItems.Add(MoveTemp(Row));
		}
	}

	ListView->RequestListRefresh();
}

TSharedRef<ITableRow> SEnhancedInputTab::OnGenerateRow(TSharedPtr<FEnhancedInputDisplayItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (Item->bIsHeader)
	{
		return SNew(SEnhancedInputContextHeaderRow, OwnerTable)
			.Item(Item);
	}

	return SNew(SEnhancedInputRow, OwnerTable)
		.Item(Item);
}

#undef LOCTEXT_NAMESPACE
