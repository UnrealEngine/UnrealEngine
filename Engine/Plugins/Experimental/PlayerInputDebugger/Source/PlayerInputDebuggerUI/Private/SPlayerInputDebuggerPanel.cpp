// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SPlayerInputDebuggerPanel.h"

#include "IInputDebugSession.h"
#include "PlayerInputDebuggerModel.h"
#include "SEnhancedInputTab.h"
#include "SGlobalInputInfoSection.h"
#include "SInputDevicesTab.h"
#include "SInputReplayTab.h"
#include "SPlayerInputEventsTab.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ITargetDeviceProxy.h"
#include "ITargetDeviceProxyManager.h"
#include "ITargetDeviceServicesModule.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Modules/ModuleManager.h"
#include "PlatformInfo.h"
#include "PlayerInputDebuggerMessages.h"
#include "Styling/AppStyle.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SPlayerInputDebuggerPanel"

namespace PlayerInputDebuggerTabs
{
	static const FName InputEvents   ("PlayerInputDebugger.InputEvents");
	static const FName InputDevices  ("PlayerInputDebugger.InputDevices");
	static const FName EnhancedInput ("PlayerInputDebugger.EnhancedInput");
	static const FName InputReplay   ("PlayerInputDebugger.InputReplay");
}

namespace PlayerInputDebuggerEndpoint
{
	/**
	 * True when the string is a dotted-quad IPv4 literal. Such an address can be
	 * registered directly; anything else (a console devkit name) would be handed
	 * to getaddrinfo and fail with SE_HOST_NOT_FOUND on networks that do not
	 * resolve devkit names, so it is routed to the address box instead.
	 */
	static bool LooksLikeIPv4Literal(const FString& Host)
	{
		TArray<FString> Octets;
		if (Host.ParseIntoArray(Octets, TEXT("."), /*InCullEmpty*/ false) != 4)
		{
			return false;
		}

		for (const FString& Octet : Octets)
		{
			if (Octet.IsEmpty() || !Octet.IsNumeric() || FCString::Atoi(*Octet) > 255)
			{
				return false;
			}
		}
		return true;
	}
}

void SPlayerInputDebuggerPanel::Construct(const FArguments& InArgs)
{
	Extensions = InArgs._Extensions;

	// Build the tab content widgets up front so we can pass them into
	// the spawner lambdas and connect/disconnect sessions on all of them.
	SAssignNew(PlayerInputEventsTab, SPlayerInputEventsTab).Extensions(Extensions);
	SAssignNew(DevicesTab,           SInputDevicesTab).Extensions(Extensions);
	SAssignNew(EnhancedInputTab,     SEnhancedInputTab).Extensions(Extensions);
	SAssignNew(ReplayTab,            SInputReplayTab).Extensions(Extensions);
	SAssignNew(GlobalInfoSection,    SGlobalInputInfoSection);

	// Lets a capture running in this process flag the input this UI generates
	// (see FInputDebugEventRecord::bRoutedToDebuggerUI). Sub-tab contents and
	// their SDockTabs (see RegisterSubTabs) are tagged individually because they
	// can be floated out of the panel's widget tree. Combo/menu popups live in
	// Slate's menu stack, not under us, so input to them is not flagged.
	const FName DebuggerUITag(UE::PlayerInputDebugger::DebuggerUIWidgetTag);
	AddMetadata(MakeShared<FTagMetaData>(DebuggerUITag));
	PlayerInputEventsTab->AddMetadata(MakeShared<FTagMetaData>(DebuggerUITag));
	DevicesTab->AddMetadata(MakeShared<FTagMetaData>(DebuggerUITag));
	EnhancedInputTab->AddMetadata(MakeShared<FTagMetaData>(DebuggerUITag));
	ReplayTab->AddMetadata(MakeShared<FTagMetaData>(DebuggerUITag));

	TSharedPtr<SDockTab> ParentTab = InArgs._ParentTab;
	check(ParentTab.IsValid());

	RegisterSubTabs(ParentTab);

	TSharedRef<SWidget> TabContent = TabManager->RestoreFrom(
		TabLayout.ToSharedRef(), TSharedPtr<SWindow>()).ToSharedRef();

	// -----------------------------------------------------------------------
	// Window menu — lets the user re-open sub-tabs they've closed.
	// -----------------------------------------------------------------------
	TSharedPtr<FUICommandList> CommandList = MakeShared<FUICommandList>();
	TWeakPtr<FTabManager> WeakTabManager = TabManager;

	const auto ToggleTab = [](TWeakPtr<FTabManager> InMgr, FName InTab)
	{
		if (TSharedPtr<FTabManager> Mgr = InMgr.Pin())
		{
			if (TSharedPtr<SDockTab> Existing = Mgr->FindExistingLiveTab(InTab))
			{
				Existing->RequestCloseTab();
			}
			else
			{
				Mgr->TryInvokeTab(InTab);
			}
		}
	};
	const auto IsTabVisible = [](TWeakPtr<FTabManager> InMgr, FName InTab) -> bool
	{
		if (TSharedPtr<FTabManager> Mgr = InMgr.Pin())
		{
			return Mgr->FindExistingLiveTab(InTab).IsValid();
		}
		return false;
	};

	FMenuBarBuilder MenuBarBuilder(CommandList);
	MenuBarBuilder.AddPullDownMenu(
		LOCTEXT("WindowMenuLabel", "Window"),
		FText::GetEmpty(),
		FNewMenuDelegate::CreateLambda([WeakTabManager, ToggleTab, IsTabVisible](FMenuBuilder& Builder)
		{
			Builder.AddMenuEntry(
				LOCTEXT("TabInputEvents",  "Input Events"),
				FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakTabManager, ToggleTab]()  { ToggleTab(WeakTabManager, PlayerInputDebuggerTabs::InputEvents); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakTabManager, IsTabVisible]() { return IsTabVisible(WeakTabManager, PlayerInputDebuggerTabs::InputEvents); })
				), NAME_None, EUserInterfaceActionType::ToggleButton);

			Builder.AddMenuEntry(
				LOCTEXT("TabInputDevices", "Input Devices"),
				FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakTabManager, ToggleTab]()  { ToggleTab(WeakTabManager, PlayerInputDebuggerTabs::InputDevices); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakTabManager, IsTabVisible]() { return IsTabVisible(WeakTabManager, PlayerInputDebuggerTabs::InputDevices); })
				), NAME_None, EUserInterfaceActionType::ToggleButton);

			Builder.AddMenuEntry(
				LOCTEXT("TabEnhancedInput", "Enhanced Input"),
				FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakTabManager, ToggleTab]()  { ToggleTab(WeakTabManager, PlayerInputDebuggerTabs::EnhancedInput); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakTabManager, IsTabVisible]() { return IsTabVisible(WeakTabManager, PlayerInputDebuggerTabs::EnhancedInput); })
				), NAME_None, EUserInterfaceActionType::ToggleButton);

			Builder.AddMenuEntry(
				LOCTEXT("TabInputReplay", "Record / Playback"),
				FText::GetEmpty(), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakTabManager, ToggleTab]()  { ToggleTab(WeakTabManager, PlayerInputDebuggerTabs::InputReplay); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakTabManager, IsTabVisible]() { return IsTabVisible(WeakTabManager, PlayerInputDebuggerTabs::InputReplay); })
				), NAME_None, EUserInterfaceActionType::ToggleButton);
		})
	);

	TSharedRef<SWidget> MenuBarWidget = MenuBarBuilder.MakeWidget();
	TabManager->SetMenuMultiBox(MenuBarBuilder.GetMultiBox(), MenuBarWidget);

	// -----------------------------------------------------------------------
	// Root layout: menu bar / connection bar / PC selector / global info / tab area
	// -----------------------------------------------------------------------
	ChildSlot
	[
		SNew(SVerticalBox)

		// Window menu bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MenuBarWidget
		]

		// Instance connection bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.f, 4.f, 6.f, 0.f)
		[
			MakeConnectionBar()
		]

		// Player controller selector
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.f, 4.f, 6.f, 4.f)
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
				SAssignNew(PCCombo, SComboBox<TSharedPtr<FInputDebugPlayerControllerInfo>>)
				.OptionsSource(&PCEntries)
				.OnGenerateWidget(this, &SPlayerInputDebuggerPanel::MakePCComboEntry)
				.OnSelectionChanged(this, &SPlayerInputDebuggerPanel::OnPCSelected)
				.Content()
				[
					SNew(STextBlock)
					.Text(this, &SPlayerInputDebuggerPanel::GetSelectedPCText)
				]
			]
		]

		// Global input overview — always visible above the tab area
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			GlobalInfoSection.ToSharedRef()
		]

		// Dockable tab area
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
			.Padding(FMargin(0.f, 2.f))
			[
				TabContent
			]
		]

		// Console command bar — runs commands on the connected instance
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.f, 4.f, 6.f, 6.f)
		[
			MakeConsoleBar()
		]
	];

	FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	Model.OnInstancesChanged().AddSP(this, &SPlayerInputDebuggerPanel::OnDiscoveredInstancesChanged);
	Model.OnSessionChanged().AddSP(this, &SPlayerInputDebuggerPanel::OnModelSessionChanged);
	Model.OnPlayerControllersChanged().AddSP(this, &SPlayerInputDebuggerPanel::OnPlayerControllersChanged);

	OnDiscoveredInstancesChanged();
	OnModelSessionChanged();
	OnPlayerControllersChanged();

	if (InArgs._bAutoConnectToLocalInstance)
	{
		bEnabledAutoConnect = true;
		Model.AddAutoConnectRequest();
	}
}

SPlayerInputDebuggerPanel::~SPlayerInputDebuggerPanel()
{
	// Closing the debugger removes the capture overhead it caused, but a
	// session a script opened on its own is left running.
	if (FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet())
	{
		Model->OnInstancesChanged().RemoveAll(this);
		Model->OnSessionChanged().RemoveAll(this);
		Model->OnPlayerControllersChanged().RemoveAll(this);
		if (bEnabledAutoConnect)
		{
			Model->RemoveAutoConnectRequest();
		}
		// Keep an auto-connected session when a script still wants auto-connect.
		const bool bAutoConnected = bEnabledAutoConnect && Model->IsSessionFromAutoConnect() && !Model->IsAutoConnectToLocalInstanceEnabled();
		if (bConnectedSession || bAutoConnected)
		{
			Model->Disconnect();
		}
	}

	if (TabManager.IsValid())
	{
		TabManager->UnregisterAllTabSpawners();
		TabManager.Reset();
	}
}

void SPlayerInputDebuggerPanel::RegisterSubTabs(const TSharedPtr<SDockTab>& ParentTab)
{
	// Local tab manager — parented to the host tab so sub-tabs are scoped to
	// this window and can be dragged/docked within it.
	TabManager = FGlobalTabmanager::Get()->NewTabManager(ParentTab.ToSharedRef());

	const FString LayoutIni = Extensions.LayoutIniFileName;
	TabManager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateLambda(
		[LayoutIni](const TSharedRef<FTabManager::FLayout>& InLayout)
		{
			if (!LayoutIni.IsEmpty() && InLayout->GetPrimaryArea().Pin().IsValid())
			{
				FLayoutSaveRestore::SaveToConfig(LayoutIni, InLayout);
			}
		}));

	// Save layout and tear down areas when the host tab is closed.
	ParentTab->AddMetadata(MakeShared<FTagMetaData>(FName(UE::PlayerInputDebugger::DebuggerUIWidgetTag)));
	ParentTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(
		this, &SPlayerInputDebuggerPanel::OnParentTabClosed));

	// Register a spawner for each sub-tab.  The lambdas capture a TSharedRef to
	// the already-constructed content widget so the same instance is reused if
	// the tab is closed and re-opened via the Window menu.
	{
		TSharedRef<SPlayerInputEventsTab> Content = PlayerInputEventsTab.ToSharedRef();
		TabManager->RegisterTabSpawner(PlayerInputDebuggerTabs::InputEvents,
			FOnSpawnTab::CreateLambda([Content](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.AddMetaData<FTagMetaData>(FName(UE::PlayerInputDebugger::DebuggerUIWidgetTag))
					.TabRole(ETabRole::PanelTab)
					.Label(LOCTEXT("TabInputEvents", "Input Events"))
					[ Content ];
			}))
			.SetDisplayName(LOCTEXT("TabInputEvents", "Input Events"));
	}
	{
		TSharedRef<SInputDevicesTab> Content = DevicesTab.ToSharedRef();
		TabManager->RegisterTabSpawner(PlayerInputDebuggerTabs::InputDevices,
			FOnSpawnTab::CreateLambda([Content](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.AddMetaData<FTagMetaData>(FName(UE::PlayerInputDebugger::DebuggerUIWidgetTag))
					.TabRole(ETabRole::PanelTab)
					.Label(LOCTEXT("TabInputDevices", "Input Devices"))
					[ Content ];
			}))
			.SetDisplayName(LOCTEXT("TabInputDevices", "Input Devices"));
	}
	{
		TSharedRef<SEnhancedInputTab> Content = EnhancedInputTab.ToSharedRef();
		TabManager->RegisterTabSpawner(PlayerInputDebuggerTabs::EnhancedInput,
			FOnSpawnTab::CreateLambda([Content](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.AddMetaData<FTagMetaData>(FName(UE::PlayerInputDebugger::DebuggerUIWidgetTag))
					.TabRole(ETabRole::PanelTab)
					.Label(LOCTEXT("TabEnhancedInput", "Enhanced Input"))
					[ Content ];
			}))
			.SetDisplayName(LOCTEXT("TabEnhancedInput", "Enhanced Input"));
	}
	{
		TSharedRef<SInputReplayTab> Content = ReplayTab.ToSharedRef();
		TabManager->RegisterTabSpawner(PlayerInputDebuggerTabs::InputReplay,
			FOnSpawnTab::CreateLambda([Content](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.AddMetaData<FTagMetaData>(FName(UE::PlayerInputDebugger::DebuggerUIWidgetTag))
					.TabRole(ETabRole::PanelTab)
					.Label(LOCTEXT("TabInputReplay", "Record / Playback"))
					[ Content ];
			}))
			.SetDisplayName(LOCTEXT("TabInputReplay", "Record / Playback"));
	}

	// Default layout: all four tabs in a single stack, Enhanced Input
	// foregrounded. The layout name is versioned so persisted layouts from
	// before a tab was added fall back to this default and show the new tab.
	TabLayout = FTabManager::NewLayout("Standalone_PlayerInputDebugger_Layout_v2")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->AddTab(PlayerInputDebuggerTabs::InputEvents,   ETabState::OpenedTab)
				->AddTab(PlayerInputDebuggerTabs::InputDevices,  ETabState::OpenedTab)
				->AddTab(PlayerInputDebuggerTabs::EnhancedInput, ETabState::OpenedTab)
				->AddTab(PlayerInputDebuggerTabs::InputReplay,   ETabState::OpenedTab)
				->SetForegroundTab(PlayerInputDebuggerTabs::EnhancedInput)
			)
		);

	if (!LayoutIni.IsEmpty())
	{
		TabLayout = FLayoutSaveRestore::LoadFromConfig(LayoutIni, TabLayout.ToSharedRef());
	}
}

void SPlayerInputDebuggerPanel::OnParentTabClosed(TSharedRef<SDockTab> /*ClosedTab*/)
{
	if (TabManager.IsValid())
	{
		if (!Extensions.LayoutIniFileName.IsEmpty())
		{
			FLayoutSaveRestore::SaveToConfig(Extensions.LayoutIniFileName, TabManager->PersistLayout());
		}
		TabManager->CloseAllAreas();
	}
}

/* Connection bar
 *****************************************************************************/

TSharedRef<SWidget> SPlayerInputDebuggerPanel::MakeConnectionBar()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("InstanceLabel", "Instance:"))
		]

		+ SHorizontalBox::Slot()
		.MaxWidth(420.f)
		.AutoWidth()
		[
			SAssignNew(InstanceCombo, SComboBox<TSharedPtr<FInstanceOption>>)
			.OptionsSource(&InstanceOptions)
			.OnGenerateWidget(this, &SPlayerInputDebuggerPanel::MakeInstanceComboEntry)
			.OnSelectionChanged(this, &SPlayerInputDebuggerPanel::OnInstanceSelected)
			.Content()
			[
				SNew(STextBlock)
				.Text(this, &SPlayerInputDebuggerPanel::GetSelectedInstanceText)
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("RefreshInstancesTooltip", "Ping for running instances now"))
			.OnClicked_Lambda([this]() -> FReply
			{
				FPlayerInputDebuggerModel::Get().RefreshInstances();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Refresh"))
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("DisconnectBtn", "Disconnect"))
			.IsEnabled_Lambda([this]() { return GetSession().IsValid(); })
			.OnClicked_Lambda([this]() -> FReply
			{
				FPlayerInputDebuggerModel::Get().Disconnect();
				return FReply::Handled();
			})
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(10.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &SPlayerInputDebuggerPanel::GetConnectionStatusText)
			.ColorAndOpacity(this, &SPlayerInputDebuggerPanel::GetConnectionStatusColor)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(10.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &SPlayerInputDebuggerPanel::GetCapabilityWarningText)
			.ColorAndOpacity(FLinearColor(0.9f, 0.6f, 0.2f))
			.Visibility_Lambda([this]()
			{
				return GetCapabilityWarningText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
			})
		]

		// Endpoint registration for devices multicast discovery cannot reach:
		// pick a discovered target, or type an endpoint by hand. Consoles are
		// identified by a devkit name that is not network-routable, so picking
		// one only pre-fills the address box for the user to enter the IP.
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNullWidget::NullWidget
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(SComboButton)
			.ToolTipText(LOCTEXT("AddDeviceTooltip",
				"Add a unicast UDP messaging endpoint for a device that multicast discovery cannot reach (e.g. a console devkit on another subnet).\n"
				"The game on the device must be launched with -Messaging -UDPMESSAGING_TRANSPORT_UNICAST=0.0.0.0:<port>."))
			.OnGetMenuContent(this, &SPlayerInputDebuggerPanel::MakeAddDeviceMenu)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AddDeviceBtn", "Add Device"))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.f, 0.f, 0.f, 0.f)
		[
			SAssignNew(StaticEndpointInput, SEditableTextBox)
			.MinDesiredWidth(140.f)
			.HintText(LOCTEXT("StaticEndpointHint", "ip:port"))
			.ToolTipText(LOCTEXT("StaticEndpointTooltip", "Add a messaging endpoint by address, e.g. 10.1.168.89:6667. Use the console's game-network IP (not its devkit name) and the port the game pinned with -UDPMESSAGING_TRANSPORT_UNICAST."))
			.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitType)
			{
				if (CommitType == ETextCommit::OnEnter)
				{
					CommitManualEndpoint();
				}
			})
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddEndpointBtn", "Add"))
			.ToolTipText(LOCTEXT("AddEndpointTooltip", "Register the address to the left as a messaging endpoint."))
			.OnClicked_Lambda([this]() -> FReply
			{
				CommitManualEndpoint();
				return FReply::Handled();
			})
		];
}

TSharedRef<SWidget> SPlayerInputDebuggerPanel::MakeConsoleBar()
{
	// This is a remote console: commands run on the connected instance, unlike
	// the program's log-window input box, which targets the local app process.
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ConsoleLabel", "Console:"))
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SAssignNew(ConsoleInput, SEditableTextBox)
			.HintText(LOCTEXT("ConsoleHint", "Console command to run on the connected instance"))
			.IsEnabled_Lambda([this]() { return GetSession().IsValid() && GetSession()->GetState() == EInputDebugSessionState::Connected; })
			.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitType)
			{
				if (CommitType == ETextCommit::OnEnter)
				{
					SubmitConsoleCommand();
				}
			})
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("ConsoleSendBtn", "Run"))
			.ToolTipText(LOCTEXT("ConsoleSendTooltip", "Run this console command on the connected instance."))
			.IsEnabled_Lambda([this]() { return GetSession().IsValid() && GetSession()->GetState() == EInputDebugSessionState::Connected; })
			.OnClicked_Lambda([this]() -> FReply
			{
				SubmitConsoleCommand();
				return FReply::Handled();
			})
		];
}

void SPlayerInputDebuggerPanel::SubmitConsoleCommand()
{
	if (!ConsoleInput.IsValid() || !GetSession().IsValid())
	{
		return;
	}

	const FString Command = ConsoleInput->GetText().ToString().TrimStartAndEnd();
	if (Command.IsEmpty())
	{
		return;
	}

	GetSession()->ExecuteConsoleCommand(Command);
	ConsoleInput->SetText(FText::GetEmpty());
	// Keep focus so the user can fire several commands in a row.
	FSlateApplication::Get().SetKeyboardFocus(ConsoleInput);
}

void SPlayerInputDebuggerPanel::OnDiscoveredInstancesChanged()
{
	InstanceOptions.Reset();

	for (const FPlayerInputDebuggerInstance& Instance : FPlayerInputDebuggerModel::Get().GetInstances())
	{
		TSharedPtr<FInstanceOption> Option = MakeShared<FInstanceOption>();
		Option->Info = Instance.Info;
		Option->bIsThisProcess = Instance.bIsThisProcess;

		// Platform, config, and target type (target type omitted for older
		// instances that predate the TargetType field).
		FString Details = Instance.Info.PlatformName + TEXT(", ") + Instance.Info.BuildConfiguration;
		if (!Instance.Info.TargetType.IsEmpty())
		{
			Details += TEXT(", ") + Instance.Info.TargetType;
		}

		Option->DisplayName = FText::Format(
			Option->bIsThisProcess
				? LOCTEXT("InstanceEntryLocalFmt", "{0} — {1} ({2}) [this process]")
				: LOCTEXT("InstanceEntryFmt", "{0} — {1} ({2})"),
			FText::FromString(Instance.Info.InstanceName),
			FText::FromString(Instance.Info.ProjectName),
			FText::FromString(Details));
		InstanceOptions.Add(MoveTemp(Option));
	}

	if (InstanceCombo.IsValid())
	{
		InstanceCombo->RefreshOptions();
	}
}

const TSharedPtr<IInputDebugSession>& SPlayerInputDebuggerPanel::GetSession() const
{
	// TryGet: attributes can still be evaluated after the model's Shutdown(), and Get() would recreate it.
	static const TSharedPtr<IInputDebugSession> NoSession;
	const FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet();
	return Model ? Model->GetSession() : NoSession;
}

void SPlayerInputDebuggerPanel::OnModelSessionChanged()
{
	const TSharedPtr<IInputDebugSession>& Session = GetSession();
	if (!Session.IsValid())
	{
		bConnectedSession = false;
	}

	DevicesTab->SetSession(Session);
	EnhancedInputTab->SetSession(Session);
	ReplayTab->SetSession(Session);
	GlobalInfoSection->SetSession(Session);
}

FText SPlayerInputDebuggerPanel::GetConnectionStatusText() const
{
	return GetSession().IsValid() ? GetSession()->GetStatusText() : LOCTEXT("NoSession", "Not connected");
}

FSlateColor SPlayerInputDebuggerPanel::GetConnectionStatusColor() const
{
	if (GetSession().IsValid())
	{
		switch (GetSession()->GetState())
		{
		case EInputDebugSessionState::Connected:  return FLinearColor(0.2f, 0.9f, 0.2f);
		case EInputDebugSessionState::Connecting: return FLinearColor(0.9f, 0.9f, 0.2f);
		case EInputDebugSessionState::Lost:       return FLinearColor(0.9f, 0.5f, 0.1f);
		default:                                  break;
		}
	}
	return FLinearColor(0.5f, 0.5f, 0.5f);
}

FText SPlayerInputDebuggerPanel::GetCapabilityWarningText() const
{
	using namespace UE::PlayerInputDebugger;

	if (!GetSession().IsValid() || GetSession()->GetState() != EInputDebugSessionState::Connected)
	{
		return FText::GetEmpty();
	}

	const uint32 Capabilities = GetSession()->GetCapabilityFlags();
	TArray<FText> Warnings;
	if (!(Capabilities & ECapability::SlateEvents))
	{
		Warnings.Add(LOCTEXT("NoSlateEvents", "Slate events unavailable in this build"));
	}
	else if (!(Capabilities & ECapability::SlateRoutingEvents))
	{
		Warnings.Add(LOCTEXT("NoSlateRoutingEvents", "Slate focus/navigation/cursor and unhandled events unavailable (older instance)"));
	}
	if (!(Capabilities & ECapability::PlayerInputEvents))
	{
		Warnings.Add(LOCTEXT("NoPlayerEvents", "Player input events unavailable in this build"));
	}
	if (!(Capabilities & ECapability::InputComponentStack))
	{
		Warnings.Add(LOCTEXT("NoInputStack", "Input component stack unavailable in this build"));
	}

	return Warnings.IsEmpty() ? FText::GetEmpty() : FText::Join(LOCTEXT("WarningSeparator", " • "), Warnings);
}

TSharedRef<SWidget> SPlayerInputDebuggerPanel::MakeInstanceComboEntry(TSharedPtr<FInstanceOption> Option)
{
	return SNew(STextBlock)
		.Text(Option.IsValid() ? Option->DisplayName : LOCTEXT("NullInstance", "(none)"))
		.Margin(FMargin(4.f, 2.f));
}

void SPlayerInputDebuggerPanel::OnInstanceSelected(TSharedPtr<FInstanceOption> Option, ESelectInfo::Type SelectInfo)
{
	FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	if (Option.IsValid() && Option->Info.InstanceId != Model.GetConnectedInstanceId())
	{
		bConnectedSession = Model.ConnectToInstance(Option->Info.InstanceId);
	}
}

FText SPlayerInputDebuggerPanel::GetSelectedInstanceText() const
{
	const FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet();
	if (const TSharedPtr<IInputDebugSession>& Session = GetSession(); Session && Model)
	{
		const FGuid& ConnectedInstanceId = Model->GetConnectedInstanceId();
		for (const TSharedPtr<FInstanceOption>& Option : InstanceOptions)
		{
			if (Option->Info.InstanceId == ConnectedInstanceId)
			{
				return Option->DisplayName;
			}
		}
		return FText::FromString(Session->GetInstanceInfo().InstanceName);
	}
	return LOCTEXT("SelectInstanceHint", "(select an instance)");
}

TSharedRef<SWidget> SPlayerInputDebuggerPanel::MakeAddDeviceMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("DevicesSection", "Devices"));

	// Same discovery stack as the editor's Platforms menu and Device Manager.
	TArray<TSharedPtr<ITargetDeviceProxy>> Proxies;
	if (ITargetDeviceServicesModule* DeviceServices = FModuleManager::LoadModulePtr<ITargetDeviceServicesModule>(TEXT("TargetDeviceServices")))
	{
		DeviceServices->GetDeviceProxyManager()->GetProxies(NAME_None, /*IncludeUnshared*/ true, Proxies);
	}

	Proxies.RemoveAll([](const TSharedPtr<ITargetDeviceProxy>& Proxy)
	{
		return !Proxy.IsValid() || Proxy->IsAggregated() || Proxy->GetName().IsEmpty();
	});
	Proxies.Sort([](const TSharedPtr<ITargetDeviceProxy>& A, const TSharedPtr<ITargetDeviceProxy>& B)
	{
		return A->GetName() < B->GetName();
	});

	if (Proxies.IsEmpty())
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("NoDevicesEntry", "Searching for devices..."),
			LOCTEXT("NoDevicesEntryTooltip", "No targets discovered yet. Discovery needs the platform SDK installed and the device visible to it; the list refreshes while this menu is closed."),
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
	}

	for (const TSharedPtr<ITargetDeviceProxy>& Proxy : Proxies)
	{
		// Platform icon resolved the same way as the Project Launcher device
		// list; the core style registers these brushes in programs too.
		FSlateIcon PlatformIcon;
		if (const PlatformInfo::FTargetPlatformInfo* Platform = PlatformInfo::FindPlatformInfo(FName(*Proxy->GetTargetPlatformName(NAME_None))))
		{
			PlatformIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), Platform->GetIconStyleName(EPlatformIconSize::Normal));
		}

		const FString DeviceName = Proxy->GetName();
		const FText Label = FText::Format(LOCTEXT("DeviceEntryFmt", "{0} ({1})"),
			FText::FromString(DeviceName),
			Proxy->GetPlatformDisplayName(NAME_None));

		// A device whose name is already an IP can be added directly; a console
		// devkit name has to be turned into the game-network IP by hand.
		const FText ActionLine = PlayerInputDebuggerEndpoint::LooksLikeIPv4Literal(DeviceName)
			? FText::Format(LOCTEXT("DeviceEntryAddFmt", "Adds messaging endpoint {0}:{1}."),
				FText::FromString(DeviceName), FText::FromString(DeviceEndpointPort))
			: LOCTEXT("DeviceEntryFillHint", "Devkit name is not network-routable: fills the address box so you can enter the console's game-network IP.");
		const FText Tooltip = FText::Format(
			LOCTEXT("DeviceEntryTooltipFmt", "{0} {1}, claimed by {2}.\n{3}"),
			FText::FromString(Proxy->GetMake()),
			FText::FromString(Proxy->GetModel()),
			FText::FromString(Proxy->GetHostName()),
			ActionLine);

		MenuBuilder.AddMenuEntry(Label, Tooltip, PlatformIcon,
			FUIAction(FExecuteAction::CreateSP(this, &SPlayerInputDebuggerPanel::AddDeviceEndpoint, DeviceName)));
	}

	MenuBuilder.EndSection();

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("DevicePortSection", "Messaging Port"));
	MenuBuilder.AddWidget(
		SNew(SBox)
		.Padding(FMargin(8.f, 2.f))
		[
			SNew(SEditableTextBox)
			.Text_Lambda([this]() { return FText::FromString(DeviceEndpointPort); })
			.ToolTipText(LOCTEXT("DevicePortTooltip",
				"UDP port the game's message bus listens on. The game must pin it at launch:\n-Messaging -UDPMESSAGING_TRANSPORT_UNICAST=0.0.0.0:<port>"))
			.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type)
			{
				DeviceEndpointPort = NewText.ToString().TrimStartAndEnd();
			})
		],
		FText::GetEmpty());
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SPlayerInputDebuggerPanel::AddDeviceEndpoint(FString DeviceName)
{
	FString Port = DeviceEndpointPort.TrimStartAndEnd();
	if (Port.IsEmpty() || !Port.IsNumeric())
	{
		Port = TEXT("6667");
	}

	const FString Endpoint = FString::Printf(TEXT("%s:%s"), *DeviceName, *Port);

	// GetName() is a routable IP for some platforms but a devkit name for
	// consoles. Only register a literal IP straight away; for a name, drop it in
	// the address box so the user can replace it with the game-network IP rather
	// than spamming failed host lookups.
	if (PlayerInputDebuggerEndpoint::LooksLikeIPv4Literal(DeviceName))
	{
		FPlayerInputDebuggerModel::Get().AddStaticEndpoint(Endpoint);
	}
	else if (StaticEndpointInput.IsValid())
	{
		StaticEndpointInput->SetText(FText::FromString(Endpoint));
		FSlateApplication::Get().SetKeyboardFocus(StaticEndpointInput);
	}
}

void SPlayerInputDebuggerPanel::CommitManualEndpoint()
{
	if (StaticEndpointInput.IsValid())
	{
		const FString Endpoint = StaticEndpointInput->GetText().ToString().TrimStartAndEnd();
		if (!Endpoint.IsEmpty())
		{
			FPlayerInputDebuggerModel::Get().AddStaticEndpoint(Endpoint);
			StaticEndpointInput->SetText(FText::GetEmpty());
		}
	}
	FSlateApplication::Get().DismissAllMenus();
}

/* Player controller selection
 *****************************************************************************/

void SPlayerInputDebuggerPanel::OnPlayerControllersChanged()
{
	PCEntries.Reset();
	if (const TSharedPtr<IInputDebugSession>& Session = GetSession())
	{
		for (const FInputDebugPlayerControllerInfo& Info : Session->GetPlayerControllers())
		{
			PCEntries.Add(MakeShared<FInputDebugPlayerControllerInfo>(Info));
		}
	}

	if (PCCombo.IsValid())
	{
		PCCombo->RefreshOptions();
	}
}

TSharedRef<SWidget> SPlayerInputDebuggerPanel::MakePCComboEntry(TSharedPtr<FInputDebugPlayerControllerInfo> Entry)
{
	FText Label = LOCTEXT("NullPC", "(none)");
	if (Entry.IsValid())
	{
		Label = (Entry->PIEInstance != INDEX_NONE)
			? FText::Format(LOCTEXT("PCEntryPIEFmt", "{0} (PIE {1}, {2})"),
				FText::FromString(Entry->DisplayName), FText::AsNumber(Entry->PIEInstance), FText::FromString(Entry->WorldName))
			: FText::Format(LOCTEXT("PCEntryFmt", "{0} ({1})"),
				FText::FromString(Entry->DisplayName), FText::FromString(Entry->WorldName));
	}

	return SNew(STextBlock)
		.Text(Label)
		.Margin(FMargin(4.f, 2.f));
}

void SPlayerInputDebuggerPanel::OnPCSelected(TSharedPtr<FInputDebugPlayerControllerInfo> Entry, ESelectInfo::Type SelectInfo)
{
	FPlayerInputDebuggerModel::Get().SetTargetPlayerController(Entry.IsValid() ? Entry->PlayerControllerId : INDEX_NONE);
}

FText SPlayerInputDebuggerPanel::GetSelectedPCText() const
{
	const FPlayerInputDebuggerModel* Model = FPlayerInputDebuggerModel::TryGet();
	const int32 TargetId = Model ? Model->GetTargetPlayerController() : INDEX_NONE;
	for (const TSharedPtr<FInputDebugPlayerControllerInfo>& Entry : PCEntries)
	{
		if (Entry->PlayerControllerId == TargetId)
		{
			return FText::FromString(Entry->DisplayName);
		}
	}
	return LOCTEXT("NoPCSelected", "(no player controller)");
}

#undef LOCTEXT_NAMESPACE
