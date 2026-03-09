// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPlayerInputDebugger.h"

#include "SEnhancedInputTab.h"
#include "SInputDevicesTab.h"
#include "SPlayerInputEventsTab.h"
#include "SGlobalInputInfoSection.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SPlayerInputDebugger"

void SPlayerInputDebugger::Construct(const FArguments& InArgs)
{
	// Build the three tab content widgets.
	SAssignNew(PlayerInputEventsTab, SPlayerInputEventsTab);

	SAssignNew(DevicesTab, SInputDevicesTab);

	SAssignNew(EnhancedInputTab, SEnhancedInputTab);

	SAssignNew(GlobalInfoSection, SGlobalInputInfoSection);

	TSharedRef<SWidgetSwitcher> Switcher = SAssignNew(TabSwitcher, SWidgetSwitcher)
		+ SWidgetSwitcher::Slot() [ PlayerInputEventsTab.ToSharedRef() ]
		+ SWidgetSwitcher::Slot() [ DevicesTab.ToSharedRef() ]
		+ SWidgetSwitcher::Slot() [ EnhancedInputTab.ToSharedRef() ];

	// Tab bar helper lambda
	auto MakeTabButton = [this](int32 TabIndex, const FText& Label) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this, TabIndex]()
			{
				return ActiveTabIndex == TabIndex ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, TabIndex](ECheckBoxState NewState)
			{
				if (NewState == ECheckBoxState::Checked)
				{
					ActiveTabIndex = TabIndex;
					TabSwitcher->SetActiveWidgetIndex(TabIndex);
				}
			})
			.Padding(FMargin(10.f, 4.f))
			[
				SNew(STextBlock)
				.Text(Label)
			];
	};

	ChildSlot
	[
		SNew(SVerticalBox)

		// Player controller selector
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.f, 6.f, 6.f, 4.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PCLabel", "Player Controller:"))
			]

			+ SHorizontalBox::Slot()
			.MaxWidth(320.f)
			.AutoWidth()
			[
				SAssignNew(PCCombo, SComboBox<TSharedPtr<FPlayerControllerEntry>>)
				.OptionsSource(&PCEntries)
				.OnGenerateWidget(this, &SPlayerInputDebugger::MakePCComboEntry)
				.OnSelectionChanged(this, &SPlayerInputDebugger::OnPCSelected)
				.Content()
				[
					SNew(STextBlock)
					.Text(this, &SPlayerInputDebugger::GetSelectedPCText)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("RefreshTooltip", "Refresh player controller list"))
				.OnClicked_Lambda([this]() -> FReply
				{
					RefreshPlayerControllers();
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Refresh"))
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
				]
			]
		]

		// Tab bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(FMargin(0.f))
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeTabButton(0, LOCTEXT("TabInputEvents", "Input Events"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeTabButton(1, LOCTEXT("TabInputDevices", "Input Devices"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeTabButton(2, LOCTEXT("TabEnhancedInput", "Enhanced Input"))
				]
			]
		]

		// Global input overview (always visible, below tab bar)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			GlobalInfoSection.ToSharedRef()
		]

		// Tab content
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			Switcher
		]
	];

	// BeginPIE clears stale entries; GameModePostLoginEvent repopulates as PCs are created.
	BeginPIEHandle  = FEditorDelegates::BeginPIE.AddRaw(this, &SPlayerInputDebugger::OnBeginPIE);
	EndPIEHandle    = FEditorDelegates::EndPIE.AddRaw(this, &SPlayerInputDebugger::OnEndPIE);
	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddRaw(this, &SPlayerInputDebugger::OnGameModePostLogin);
	LogoutHandle    = FGameModeEvents::OnGameModeLogoutEvent().AddRaw(this, &SPlayerInputDebugger::OnGameModeLogout);

	// Populate if already in PIE.
	RefreshPlayerControllers();
}

SPlayerInputDebugger::~SPlayerInputDebugger()
{
	FEditorDelegates::BeginPIE.Remove(BeginPIEHandle);
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(LogoutHandle);
}

void SPlayerInputDebugger::RefreshPlayerControllers(const bool bIsPlayEnding /*= false*/)
{
	PCEntries.Empty();

	if (!GEngine)
	{
		return;
	}

	if (!bIsPlayEnding)
	{
		int32 PCIndex = 0;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType != EWorldType::PIE)
			{
				continue;
			}

			UWorld* World = Context.World();
			if (!World)
			{
				continue;
			}

			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				if (APlayerController* PC = It->Get())
				{
					TSharedPtr<FPlayerControllerEntry> Entry = MakeShared<FPlayerControllerEntry>();
					Entry->PC = PC;
					Entry->DisplayName = FText::Format(
						LOCTEXT("PCEntryFmt", "Player Controller {0} ({1})"),
						FText::AsNumber(PCIndex),
						FText::FromString(PC->GetName()));
					PCEntries.Add(MoveTemp(Entry));
					++PCIndex;
				}
			}
		}
	}

	if (PCCombo.IsValid())
	{
		PCCombo->RefreshOptions();
	}

	// Auto-select the first entry.
	if (!PCEntries.IsEmpty())
	{
		SelectEntry(PCEntries[0]);
	}
	else
	{
		SelectEntry(nullptr);
	}
}

void SPlayerInputDebugger::OnBeginPIE(const bool bIsSimulating)
{
	// Clear stale entries from any previous session.
	// The list is repopulated by OnGameModePostLogin as player controllers are created.
	PCEntries.Empty();
	if (PCCombo.IsValid())
	{
		PCCombo->RefreshOptions();
	}
	SelectEntry(nullptr);
}

void SPlayerInputDebugger::OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	RefreshPlayerControllers();
}

void SPlayerInputDebugger::OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting)
{
	// Guard against world teardown: GameModeLogoutEvent fires for each PC as the PIE
	// world is destroyed, which can occur after EndPIE has already cleared the list.
	// Refreshing during teardown would re-populate the dropdown from the dying world.
	if (GEditor && GEditor->IsPlayingSessionInEditor())
	{
		//RefreshPlayerControllers();
	}
}

void SPlayerInputDebugger::OnEndPIE(const bool bIsSimulating)
{
	PCEntries.Empty();
	if (PCCombo.IsValid())
	{
		PCCombo->RefreshOptions();
	}
	SelectEntry(nullptr);

	RefreshPlayerControllers(true);
}

void SPlayerInputDebugger::OnPCSelected(TSharedPtr<FPlayerControllerEntry> Entry, ESelectInfo::Type SelectInfo)
{
	SelectEntry(Entry);
}

void SPlayerInputDebugger::SelectEntry(TSharedPtr<FPlayerControllerEntry> Entry)
{
	SelectedEntry = Entry;
	APlayerController* PC = Entry.IsValid() ? Entry->PC.Get() : nullptr;

	if (EnhancedInputTab.IsValid())
	{
		EnhancedInputTab->SetPlayerController(PC);
	}

	if (DevicesTab.IsValid())
	{
		DevicesTab->SetPlayerController(PC);
	}

	if (PlayerInputEventsTab.IsValid())
	{
		PlayerInputEventsTab->SetPlayerController(PC);
	}

	if (GlobalInfoSection.IsValid())
	{
		GlobalInfoSection->SetPlayerController(PC);
	}
}

TSharedRef<SWidget> SPlayerInputDebugger::MakePCComboEntry(TSharedPtr<FPlayerControllerEntry> Entry)
{
	return SNew(STextBlock)
		.Text(Entry.IsValid() ? Entry->DisplayName : LOCTEXT("NullPC", "(none)"))
		.Margin(FMargin(4.f, 2.f));
}

FText SPlayerInputDebugger::GetSelectedPCText() const
{
	if (SelectedEntry.IsValid() && SelectedEntry->PC.IsValid())
	{
		return SelectedEntry->DisplayName;
	}
	return LOCTEXT("NoPCSelected", "(No player controller — start PIE)");
}

#undef LOCTEXT_NAMESPACE
