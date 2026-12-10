// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BuildStorageTool.h"
#include "Experimental/ZenServerInterface.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CompilationResult.h"
#include "Misc/MessageDialog.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"
#include "Modules/BuildVersion.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RequiredProgramMainCPPInclude.h"
#include "SBuildActivity.h"
#include "SBuildSelection.h"
#include "SBuildLogin.h"
#include "SLoginDiagnostics.h"
#include "SZenBenchmarks.h"
#include "SMessageDialog.h"
#include "StandaloneRenderer.h"
#include "BuildStorageToolStyle.h"
#include "BuildStorageToolHelpWidget.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"
#include "ZenServiceInstanceManager.h"
#include "BuildServiceInstanceManager.h"
#include "Version/AppVersionDefines.h"
#include "Parameters/BuildStorageToolParametersBuilder.h"
#include "OutputLogCreationParams.h"
#include "OutputLogModule.h"
#include "OutputLogSettings.h"
#include "StudioTelemetry.h"
#include "ZenBuildUtils.h"
#include "BuildStorageToolIPC.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Commands/Commands.h"
#include "HAL/PlatformApplicationMisc.h"
#include "String/ParseTokens.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "SBuildSelectionBeta.h"


#if PLATFORM_WINDOWS
#include "Runtime/Launch/Resources/Windows/Resource.h"
#include "Windows/WindowsApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_LINUX
#include "UnixCommonStartup.h"
#elif PLATFORM_MAC
#include "Mac/MacProgramDelegate.h"
#include "LaunchEngineLoop.h"
#else
#error "Unsupported platform!"
#endif

#define LOCTEXT_NAMESPACE "BuildStorageTool"

// These macros are not properly defined by UBT in the case of an engine program with bTreatAsEngineModule=true
// So define them here as a workaround
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(BuildStorageTool, "BuildStorageTool");

DEFINE_LOG_CATEGORY(LogBuildStorageTool);

static void OnRequestExit()
{
	RequestEngineExit(TEXT("BuildStorageTool Closed"));
}

static void HideOnCloseOverride(const TSharedRef<SWindow>& WindowBeingClosed)
{
	WindowBeingClosed->HideWindow();
}

class FBuildStorageToolCommands : public TCommands<FBuildStorageToolCommands>
{
public:
	FBuildStorageToolCommands()
		: TCommands<FBuildStorageToolCommands>(
			TEXT("BuildStorageTool"),
			LOCTEXT("BuildStorageToolCommands", "Build Storage Tool"),
			NAME_None,
			FCoreStyle::Get().GetStyleSetName())
	{
	}

	virtual void RegisterCommands() override
	{
		UI_COMMAND(GoToBuild, "Go to Build...", "Navigate to a build by entering its download URL", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::G));

		// F5 is the universal refresh shortcut on Windows and Linux. macOS apps
		// conventionally use Cmd+R; we keep F5 as a secondary chord there for
		// muscle memory of cross-platform users.
#if PLATFORM_MAC
		UI_COMMAND(Refresh, "Refresh", "Refresh build groups, builds, namespaces and buckets from the build service", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Command, EKeys::R), FInputChord(EKeys::F5));
#else
		UI_COMMAND(Refresh, "Refresh", "Refresh build groups, builds, namespaces and buckets from the build service", EUserInterfaceActionType::Button, FInputChord(EKeys::F5));
#endif
	}

	TSharedPtr<FUICommandInfo> GoToBuild;
	TSharedPtr<FUICommandInfo> Refresh;
};

class FBuildStorageToolPasteHandler : public IInputProcessor
{
public:
	using FBuildArtifactDispatcher = TFunction<void(SBuildSelection::EBuildArtifactAction, const UE::Zen::Build::FBuildReference&)>;

	void SetBuildArtifactDispatcher(FBuildArtifactDispatcher InDispatcher)
	{
		Dispatcher = MoveTemp(InDispatcher);
	}

	void SetCommandList(TSharedPtr<FUICommandList> InCommandList)
	{
		CommandList = InCommandList;
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		if (SlateApp.GetActiveModalWindow().IsValid())
		{
			return false;
		}

		// Dispatch through the app-wide CommandList first so menu-bound chords
		// (Refresh / GoToBuild / etc.) fire from anywhere in the window. The
		// CommandList is only attached to the MenuBarBuilder, which alone
		// doesn't catch shortcuts unless the menu is the focused widget.
		if (CommandList.IsValid() && CommandList->ProcessCommandBindings(InKeyEvent))
		{
			return true;
		}

		// Ctrl/Cmd+V — paste a build URL.
		if (!(InKeyEvent.IsControlDown() || InKeyEvent.IsCommandDown()) || InKeyEvent.GetKey() != EKeys::V)
		{
			return false;
		}

		if (!Dispatcher)
		{
			return false;
		}

		FString ClipboardText;
		FPlatformApplicationMisc::ClipboardPaste(ClipboardText);
		UE::Zen::Build::FBuildReference BuildReference;
		if (UE::Zen::Build::TryParseBuildReferenceFromUrl(ClipboardText, BuildReference))
		{
			Dispatcher(SBuildSelection::EBuildArtifactAction::Highlight, BuildReference);
			return true;
		}

		return false;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("BuildStorageToolPasteHandler"); }

private:
	FBuildArtifactDispatcher Dispatcher;
	TSharedPtr<FUICommandList> CommandList;
};

enum class EInterfaceMode : uint8
{
	Basic,
	Beta,
};

class FBuildStorageToolApp
{
	void ExitTool()
	{
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
	}

	void OnAboutCommandPressed()
	{
		FSlateApplication& SlateApplicaton = FSlateApplication::Get();

		if (SlateApplicaton.GetActiveModalWindow() != nullptr)
		{
			return;
		}

		TSharedPtr<SWidget> ParentWidget = SlateApplicaton.GetUserFocusedWidget(0);
		if (!ensure(ParentWidget))
		{
			return;
		}

		// Determine the position of the window so that it will spawn near the mouse, but not go off the screen.
		const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
		FSlateRect Anchor(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y);
		FVector2f AdjustedSummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor, FVector2f(441.f, 537.f), true, FVector2f::ZeroVector, Orient_Horizontal);

		TSharedPtr<SWindow> WindowDialog = SNew(SWindow)
			.AutoCenter(EAutoCenter::None)
			.ScreenPosition(AdjustedSummonLocation)
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.SizingRule(ESizingRule::Autosized)
			.Title(LOCTEXT("HelpAboutHeader", "About"));

		WindowDialog->SetContent(SNew(SBuildStorageToolHelpWidget)
			.ToolParameters(&ToolParameters)
		);

		FSlateApplication::Get().AddModalWindow(WindowDialog.ToSharedRef(), ParentWidget);
	}

	void Refresh()
	{
		if (InterfaceMode == EInterfaceMode::Basic)
		{
			if (BuildSelection.IsValid() && !BuildSelection->IsRefreshing())
			{
				BuildSelection->Refresh();
			}
		}
		else
		{
			if (BuildSelectionBeta.IsValid() && !BuildSelectionBeta->IsRefreshing())
			{
				BuildSelectionBeta->Refresh();
			}
		}
	}

	bool CanRefresh() const
	{
		// Disabled while the initial population is still running and while a
		// user-instigated refresh is in flight — both states are folded into
		// SBuildSelection::IsRefreshing().
		if (InterfaceMode == EInterfaceMode::Basic)
		{
			return BuildSelection.IsValid() && !BuildSelection->IsRefreshing();
		}
		else
		{
			return BuildSelectionBeta.IsValid() && !BuildSelectionBeta->IsRefreshing();
		}
	}

	void GoToBuild()
	{
		FSlateApplication& SlateApp = FSlateApplication::Get();

		if (SlateApp.GetActiveModalWindow() != nullptr)
		{
			return;
		}

		TSharedPtr<SWindow> DialogWindow;
		bool bConfirmed = false;

		TSharedRef<SEditableTextBox> UrlTextBox = SNew(SEditableTextBox)
			.HintText(LOCTEXT("GoToBuildHint", "Enter a build download URL..."))
			.OnTextCommitted_Lambda([&bConfirmed, &DialogWindow](const FText&, ETextCommit::Type CommitType)
			{
				if (CommitType == ETextCommit::OnEnter)
				{
					bConfirmed = true;
					if (DialogWindow.IsValid())
					{
						DialogWindow->RequestDestroyWindow();
					}
				}
			});

		DialogWindow = SNew(SWindow)
			.Title(LOCTEXT("GoToBuildTitle", "Go to Build"))
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.SizingRule(ESizingRule::Autosized)
			[
				SNew(SBox)
				.MinDesiredWidth(500.0f)
				.MaxDesiredWidth(500.0f)
				.Padding(FMargin(16.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0, 0, 0, 8)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("GoToBuildLabel", "Enter the download URL of the build to navigate to:"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0, 0, 0, 16)
					[
						UrlTextBox
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0, 0, 8, 0)
						[
							SNew(SButton)
							.Text(LOCTEXT("GoButton", "Go"))
							.OnClicked_Lambda([&bConfirmed, &DialogWindow]()
							{
								bConfirmed = true;
								DialogWindow->RequestDestroyWindow();
								return FReply::Handled();
							})
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("CancelButton", "Cancel"))
							.OnClicked_Lambda([&DialogWindow]()
							{
								DialogWindow->RequestDestroyWindow();
								return FReply::Handled();
							})
						]
					]
				]
			];

		SlateApp.AddModalWindow(DialogWindow.ToSharedRef(), Window);

		if (bConfirmed)
		{
			FString Url = UrlTextBox->GetText().ToString();
			UE::Zen::Build::FBuildReference BuildReference;
			if (UE::Zen::Build::TryParseBuildReferenceFromUrl(Url, BuildReference))
			{
				DispatchBuildArtifactAction(SBuildSelection::EBuildArtifactAction::Highlight, BuildReference);
			}
		}
	}

	void DispatchBuildArtifactAction(SBuildSelection::EBuildArtifactAction Action, const UE::Zen::Build::FBuildReference& BuildReference, bool bRebuildLists = true)
	{
		if (InterfaceMode == EInterfaceMode::Basic)
		{
			if (BuildSelection.IsValid())
			{
				BuildSelection->ActOnBuildArtifact(Action, BuildReference, bRebuildLists);
			}
		}
		else
		{
			if (BuildSelectionBeta.IsValid())
			{
				BuildSelectionBeta->ActOnBuildArtifact(Action, BuildReference, bRebuildLists);
			}
		}
	}

	bool CanExecuteExclusiveAction()
	{
		return !bLatentExclusiveOperationActive;
	}

	void OpenLoginDiagnostics()
	{
		if (TSharedPtr<SWindow> ExistingWindow = LoginDiagnosticsWindow.Pin())
		{
			ExistingWindow->BringToFront();
			return;
		}

		TSharedRef<SWindow> DiagnosticsWindow = SNew(SWindow)
			.Title(LOCTEXT("OpenLoginDiagnosticsTitle", "Login Diagnostics"))
			.ClientSize(FVector2f(820.0f, 560.0f))
			.SizingRule(ESizingRule::UserSized)
			.SupportsMaximize(true)
			.SupportsMinimize(false)
			.HasCloseButton(true)
			[
				SNew(SLoginDiagnostics)
				.BuildServiceInstance(BuildServiceInstanceManager->GetBuildServiceInstance())
				.FailureSupportMessage(FText::FromString(ToolParameters.GeneralParameters.FailureSupportMessage))
			];

		LoginDiagnosticsWindow = DiagnosticsWindow;
		FSlateApplication::Get().AddWindowAsNativeChild(DiagnosticsWindow, Window.ToSharedRef());
	}

	void OpenBenchmarks()
	{
		if (TSharedPtr<SWindow> ExistingWindow = BenchmarksWindow.Pin())
		{
			ExistingWindow->BringToFront();
			return;
		}

		TSharedRef<SWindow> NewWindow = SNew(SWindow)
			.Title(LOCTEXT("OpenBenchmarksTitle", "Benchmarks"))
			.ClientSize(FVector2f(900.0f, 640.0f))
			.SizingRule(ESizingRule::UserSized)
			.SupportsMaximize(true)
			.SupportsMinimize(false)
			.HasCloseButton(true)
			[
				SNew(SZenBenchmarks)
				.ZenServiceInstance(ZenServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
				.CloudServiceHost_Lambda([this]()
				{
					TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstanceManager->GetBuildServiceInstance();
					return ServiceInstance.IsValid() ? FString(ServiceInstance->GetEffectiveDomain()) : FString();
				})
				.DefaultDiskPath(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Benchmark")))
			];

		BenchmarksWindow = NewWindow;
		FSlateApplication::Get().AddWindowAsNativeChild(NewWindow, Window.ToSharedRef());
	}

	TSharedRef< SWidget > MakeMainMenu()
	{
		FMenuBarBuilder MenuBuilder( CommandList );
		{
			MenuBuilder.AddPullDownMenu(
				LOCTEXT( "FileMenu", "File" ),
				LOCTEXT( "FileMenu_ToolTip", "Opens the file menu" ),
				FOnGetContent::CreateRaw( this, &FBuildStorageToolApp::FillFileMenu ) );

			MenuBuilder.AddPullDownMenu(
				LOCTEXT("ToolsMenu", "Tools"),
				LOCTEXT("ToolsMenu_ToolTip", "Opens the tools menu"),
				FOnGetContent::CreateRaw(this, &FBuildStorageToolApp::FillToolsMenu) );

			MenuBuilder.AddPullDownMenu(
				LOCTEXT("InterfaceMenu", "Interface"),
				LOCTEXT("InterfaceMenu_ToolTip", "Switch between interface modes"),
				FOnGetContent::CreateRaw(this, &FBuildStorageToolApp::FillInterfaceMenu) );

			MenuBuilder.AddPullDownMenu(
				LOCTEXT( "HelpMenu", "Help" ),
				LOCTEXT( "HelpMenu_ToolTip", "Opens the help menu" ),
				FOnGetContent::CreateRaw( this, &FBuildStorageToolApp::FillHelpMenu ) );
		}

		// Create the menu bar
		TSharedRef< SWidget > MenuBarWidget = MenuBuilder.MakeWidget();
		MenuBarWidget->SetVisibility( EVisibility::Visible ); // Work around for menu bar not showing on Mac

		return MenuBarWidget;
	}

	void ExploreLogDirectory()
	{
		FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		if (!Path.Len() || !IFileManager::Get().DirectoryExists(*Path))
		{
			return;
		}

		FPlatformProcess::ExploreFolder(*FPaths::GetPath(Path));
	}

	void OpenLogWindow()
	{
		/*** Output Log Widget ***/
		FOutputLogModule& OutputLogModule = FModuleManager::Get().LoadModuleChecked<FOutputLogModule>("OutputLog");

		// hide the debug console
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("OutputLogModule.HideConsole"));
		if(ensure(CVar))
		{
			CVar->Set(true);
		}

		// setup OutputLog settings
		UOutputLogSettings* Settings = GetMutableDefault<UOutputLogSettings>();
		if(Settings)
		{
			Settings->CategoryColorizationMode = ELogCategoryColorizationMode::ColorizeWholeLine;
		}

		// Open new slate window
		FSlateApplication::Get().AddWindowAsNativeChild(
			SNew(SWindow)
			.Title(LOCTEXT("LogWindowTitle", "Build Storage Tool Log"))
			.ClientSize(FVector2f(1200.0f, 600.0f))
			.ActivationPolicy(EWindowActivationPolicy::Always)
			.SizingRule(ESizingRule::UserSized)
			.IsTopmostWindow(false)
			.FocusWhenFirstShown(false)
			.SupportsMaximize(true)
			.SupportsMinimize(true)
			.HasCloseButton(true)
			[
				OutputLogModule.MakeOutputLogWidget(FOutputLogCreationParams())
			],
			Window.ToSharedRef()
		);
	}

	TSharedRef<SWidget> FillToolsMenu()
	{
		const bool bCloseSelfOnly = false;
		const bool bSearchable = false;
		const bool bRecursivelySearchable = false;

		FMenuBuilder MenuBuilder(true,
			CommandList,
			TSharedPtr<FExtender>(),
			bCloseSelfOnly,
			&FCoreStyle::Get(),
			bSearchable,
			NAME_None,
			bRecursivelySearchable);

		MenuBuilder.AddMenuEntry(FBuildStorageToolCommands::Get().Refresh);
		MenuBuilder.AddMenuEntry(FBuildStorageToolCommands::Get().GoToBuild);

		MenuBuilder.AddMenuSeparator();

		MenuBuilder.AddMenuEntry(
					LOCTEXT("ExploreLogDirectory", "Explore Log Directory"),
					LOCTEXT("ExploreLogDirectory_ToolTip", "Explore the directory containing log files"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::ExploreLogDirectory )
					),
					NAME_None,
					EUserInterfaceActionType::Button
				);

		MenuBuilder.AddMenuEntry(
					LOCTEXT("OpenLogWindow", "Open Log Window"),
					LOCTEXT("OpenLogWindow_ToolTip", "Opens the Log Window"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::OpenLogWindow )
					),
					NAME_None,
					EUserInterfaceActionType::Button
				);

		MenuBuilder.AddMenuEntry(
					LOCTEXT("OpenLoginDiagnostics", "Open Login Diagnostics"),
					LOCTEXT("OpenLoginDiagnostics_ToolTip", "Opens the Login Diagnostics window, which shows how you are signed in to the build service: the decoded login token and its claims, or what went wrong if sign-in failed"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::OpenLoginDiagnostics )
					),
					NAME_None,
					EUserInterfaceActionType::Button
				);

		MenuBuilder.AddMenuEntry(
					LOCTEXT("OpenBenchmarks", "Open Benchmarks"),
					LOCTEXT("OpenBenchmarks_ToolTip", "Opens the Benchmarks window, which measures network latency and throughput or local disk performance using the zen utility"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::OpenBenchmarks )
					),
					NAME_None,
					EUserInterfaceActionType::Button
				);

		MenuBuilder.BeginSection(TEXT("TransferOptions"), LOCTEXT("TransferOptionsMenu", "Transfer Options"));
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("HostOverride", "Host Override"),
				LOCTEXT("HostOverride_ToolTip", "Pick a host to use for build transfers instead of automatic selection of the nearest host"),
				FNewMenuDelegate::CreateRaw(this, &FBuildStorageToolApp::OpenHostOverrideMenu));

			MenuBuilder.AddMenuEntry(
				LOCTEXT("AppendFiles", "Append Files Only"),
				LOCTEXT("AppendFiles_ToolTip", "When downloading files to a directory, only append new files, don't remove files that used to be part of a build in that directory"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleAppendFiles),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsAppendFilesSelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("CleanDestination", "Clean Extra Files"),
				LOCTEXT("CleanDestination_ToolTip", "When downloading files to a directory, any extra files (not belonging to a past build) that existed in that directory will be deleted"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleCleanDestination),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsCleanDestinationSelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("ForceRedownload", "Force Redownload"),
				LOCTEXT("ForceRedownload_ToolTip", "Forces downloads to get all data not just the data that is not already there"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleForceRedownload),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsForceRedownloadSelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("EnableScavenging", "Enable Scavenging"),
				LOCTEXT("EnableScavenging_ToolTip", "Allows downloads to find and use data from downloads elsewhere on your machine"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleScavenging),
					FCanExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::CanSelectScavenging),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsScavengingSelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("EnableVerify", "Enable Verification"),
				LOCTEXT("EnableVerify_ToolTip", "Performs a verification pass on data after it has been downloaded"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleVerify),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsVerifySelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("BoostWorkers", "Boost Downloads"),
				LOCTEXT("BoostWorkers_ToolTip", "Increases resource usage when downloading, computer may be less responsive"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(
						this, &FBuildStorageToolApp::ToggleBoostWorkers),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(
						this, &FBuildStorageToolApp::IsBoostWorkersSelected)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);
		}
		MenuBuilder.EndSection();
		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> FillInterfaceMenu()
	{
		const bool bCloseSelfOnly = false;
		const bool bSearchable = false;
		const bool bRecursivelySearchable = false;

		FMenuBuilder MenuBuilder(true,
			nullptr,
			TSharedPtr<FExtender>(),
			bCloseSelfOnly,
			&FCoreStyle::Get(),
			bSearchable,
			NAME_None,
			bRecursivelySearchable);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("InterfaceBasic", "Basic"),
			LOCTEXT("InterfaceBasic_ToolTip", "Use the standard interface"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::SetInterfaceMode, EInterfaceMode::Basic),
				FCanExecuteAction(),
				FIsActionChecked::CreateRaw(this, &FBuildStorageToolApp::CompareInterfaceMode, EInterfaceMode::Basic)
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("InterfaceBeta", "Beta"),
			LOCTEXT("InterfaceBeta_ToolTip", "Use the beta interface"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::SetInterfaceMode, EInterfaceMode::Beta),
				FCanExecuteAction(),
				FIsActionChecked::CreateRaw(this, &FBuildStorageToolApp::CompareInterfaceMode, EInterfaceMode::Beta)
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		return MenuBuilder.MakeWidget();
	}

	void OpenHostOverrideMenu(FMenuBuilder& MenuBuilder)
	{
		using namespace UE::Zen::Build;
		const FServiceSettings& ServiceSettings = BuildServiceInstanceManager->GetBuildServiceInstance()->GetSettings();

		MenuBuilder.AddMenuEntry(
			LOCTEXT("NoneHostOverride", "None"),
			LOCTEXT("NoneHostOverride_ToolTip", "Disables host overriding and restores automatic selection of nearest host when downloading"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::SetHostOverride, FString()),
				FCanExecuteAction(),
				FIsActionChecked::CreateRaw(this, &FBuildStorageToolApp::CompareHostOverride, FString())
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		TArray<FStringView> HostCandidates;
		UE::String::ParseTokens(ServiceSettings.GetHost(), ';', [&HostCandidates](FStringView Host)
		{
			HostCandidates.Emplace(Host);
		}, UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim);

		for (FStringView HostCandidate : HostCandidates)
		{
			MenuBuilder.AddMenuEntry(
				FText::FromStringView(HostCandidate),
				FText(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::SetHostOverride, FString(HostCandidate)),
					FCanExecuteAction(),
					FIsActionChecked::CreateRaw(this, &FBuildStorageToolApp::CompareHostOverride, FString(HostCandidate))
				),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);
		}
	}

	TSharedRef<SWidget> FillFileMenu()
	{
		const bool bCloseSelfOnly = false;
		const bool bSearchable = false;
		const bool bRecursivelySearchable = false;

		FMenuBuilder MenuBuilder(true,
			nullptr,
			TSharedPtr<FExtender>(),
			bCloseSelfOnly,
			&FCoreStyle::Get(),
			bSearchable,
			NAME_None,
			bRecursivelySearchable);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("Exit", "Exit"),
			LOCTEXT("Exit_ToolTip", "Exits the Storage Server UI"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::ExitTool ),
				FCanExecuteAction::CreateRaw(this, &FBuildStorageToolApp::CanExecuteExclusiveAction)
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> FillHelpMenu()
	{
		const bool bCloseSelfOnly = false;
		const bool bSearchable = false;
		const bool bRecursivelySearchable = false;

		FMenuBuilder MenuBuilder(true,
			nullptr,
			TSharedPtr<FExtender>(),
			bCloseSelfOnly,
			&FCoreStyle::Get(),
			bSearchable,
			NAME_None,
			bRecursivelySearchable);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("About", "About"),
			LOCTEXT("About_ToolTip", "Show the about dialog"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw( this, &FBuildStorageToolApp::OnAboutCommandPressed ),
				FCanExecuteAction::CreateRaw(this, &FBuildStorageToolApp::CanExecuteExclusiveAction)
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		return MenuBuilder.MakeWidget();
	}

	void OnIPCMessageReceived(const UE::BuildStorageTool::IMessage& Message)
	{
		using namespace UE::BuildStorageTool;

		if (Message.GetMessageType() == FUrlMessage::MessageType)
		{
			const FUrlMessage& UrlMessage = static_cast<const FUrlMessage&>(Message);
			UE::Zen::Build::FBuildReference BuildReference;
			if (TryParseBuildReferenceFromUrl(UrlMessage.Url, BuildReference))
			{
				SBuildSelection::EBuildArtifactAction Action = UrlMessage.Action == EUrlAction::HighlightAndDownload
					? SBuildSelection::EBuildArtifactAction::HighlightAndDownload
					: SBuildSelection::EBuildArtifactAction::Highlight;

				AsyncTask(ENamedThreads::GameThread, [this, BuildReference = MoveTemp(BuildReference), Action]()
				{
					Window->HACK_ForceToFront();
					Window->DrawAttention(FWindowDrawAttentionParameters());
					DispatchBuildArtifactAction(Action, BuildReference);
				});
			}
		}
	}

#if PLATFORM_WINDOWS
	void UpdateTaskbarProgress(bool bForceClear = false)
	{
		if (!Window.IsValid() || !BuildActivity.IsValid())
		{
			return;
		}

		TSharedPtr<FGenericWindow> NativeWindow = Window->GetNativeWindow();
		if (!NativeWindow.IsValid())
		{
			return;
		}

		HWND WindowHandle = reinterpret_cast<HWND>(NativeWindow->GetOSWindowHandle());
		if (WindowHandle == nullptr)
		{
			return;
		}

		FWindowsApplication* WindowsApplication = static_cast<FWindowsApplication*>(FSlateApplication::Get().GetPlatformApplication().Get());
		if (WindowsApplication == nullptr)
		{
			return;
		}

		TSharedPtr<FTaskbarList> TaskbarList = WindowsApplication->GetTaskbarList();
		if (!TaskbarList.IsValid())
		{
			return;
		}

		const int32 NumFailed = BuildActivity->GetFailedTransferCount();
		if (NumFailed > LastFailedTransferCount)
		{
			bDownloadFailed = true;
		}
		else if (NumFailed == 0)
		{
			bDownloadFailed = false;
		}
		LastFailedTransferCount = NumFailed;

		float Percent = 0.0f;
		ETaskbarProgressState::Type DesiredState = ETaskbarProgressState::NoProgress;
		uint64 DesiredValue = 0;

		if (!bForceClear)
		{
			switch (BuildActivity->GetAggregateProgress(Percent))
			{
			case SBuildActivity::EAggregateProgress::InProgress:
				{
					DesiredState = ETaskbarProgressState::Normal;
					DesiredValue = static_cast<uint64>(Percent);
					break;
				}

			case SBuildActivity::EAggregateProgress::Indeterminate:
				{
					DesiredState = ETaskbarProgressState::Indeterminate;
					break;
				}

			case SBuildActivity::EAggregateProgress::NoProgress:
				{
					break;
				}
			}

			if (bDownloadFailed)
			{
				DesiredState = ETaskbarProgressState::Error;
				if (DesiredValue == 0)
				{
					DesiredValue = 100;
				}
			}
		}

		if (DesiredState == ETaskbarProgressState::Error)
		{
			// The error color only renders once a non-zero value has been written, and the
			// value must be set before the state. Re-assert both every tick so caching never
			// leaves the taskbar stuck on the previous (green) state.
			TaskbarList->SetProgressValue(WindowHandle, DesiredValue, 100);
			TaskbarList->SetProgressState(WindowHandle, ETaskbarProgressState::Error);
			LastTaskbarValue = DesiredValue;
			LastTaskbarState = DesiredState;
		}
		else
		{
			if (DesiredState != LastTaskbarState)
			{
				TaskbarList->SetProgressState(WindowHandle, DesiredState);
				LastTaskbarState = DesiredState;
			}

			if (DesiredState == ETaskbarProgressState::Normal && DesiredValue != LastTaskbarValue)
			{
				TaskbarList->SetProgressValue(WindowHandle, DesiredValue, 100);
				LastTaskbarValue = DesiredValue;
			}
		}
	}
#else // PLATFORM_WINDOWS
	void UpdateTaskbarProgress(bool bForceClear = false)
	{
	}
#endif // !PLATFORM_WINDOWS

public:
	FBuildStorageToolApp(FSlateApplication& InSlate, const FBuildStorageToolParameters& InToolParameters)
		: Slate(InSlate), ToolParameters(InToolParameters)
	{
		ZenServiceInstanceManager = MakeShared<UE::Zen::FServiceInstanceManager>();
		BuildServiceInstanceManager = MakeShared<UE::Zen::Build::FServiceInstanceManager>();

		FBuildStorageToolCommands::Register();
		CommandList = MakeShared<FUICommandList>();
		CommandList->MapAction(
			FBuildStorageToolCommands::Get().GoToBuild,
			FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::GoToBuild));
		CommandList->MapAction(
			FBuildStorageToolCommands::Get().Refresh,
			FExecuteAction::CreateRaw(this, &FBuildStorageToolApp::Refresh),
			FCanExecuteAction::CreateRaw(this, &FBuildStorageToolApp::CanRefresh));

		InstallMessageDialogOverride();
		MessageListenServer.OnMessageReceived.AddRaw(this, &FBuildStorageToolApp::OnIPCMessageReceived);
		MessageListenServer.Start();
	}

	virtual ~FBuildStorageToolApp()
	{
		MessageListenServer.ShutdownJoin();
		RemoveMessageDialogOverride();
		FBuildStorageToolCommands::Unregister();
	}

	void Run()
	{
		STUDIO_TELEMETRY_SESSION_SCOPE

		Window =
			SNew(SWindow)
			.Title(GetWindowTitle())
			.ClientSize(FVector2f(1280.0f, 720.0f))
			.ActivationPolicy(EWindowActivationPolicy::Always)
			.SizingRule(ESizingRule::UserSized)
			.IsTopmostWindow(false)
			.FocusWhenFirstShown(true)
			.SupportsMaximize(true)
			.SupportsMinimize(true)
			.HasCloseButton(true)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("ToolPanel.GroupBorder"))
				[
					SNew(SVerticalBox)

					// Menu
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						MakeMainMenu()
					]

					// Login panel
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 5.0f, 0.0f)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Top)
					[
						SNew(SBuildLogin)
						.ZenServiceInstance(ZenServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						.BuildServiceInstance(BuildServiceInstanceManager.ToSharedRef(), &UE::Zen::Build::FServiceInstanceManager::GetBuildServiceInstance)
					]

					// Selection panel
					+ SVerticalBox::Slot()
					.Padding(0.0f, 10.0f, 5.0f, 10.0f)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					[
						SAssignNew(SelectionSwitcher, SWidgetSwitcher)
						.WidgetIndex(0)

						+ SWidgetSwitcher::Slot()
						[
							SAssignNew(BuildSelection, SBuildSelection)
							.ZenServiceInstance(ZenServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
							.BuildServiceInstance(BuildServiceInstanceManager.ToSharedRef(), &UE::Zen::Build::FServiceInstanceManager::GetBuildServiceInstance)
							.FailureSupportMessage(FText::FromString(ToolParameters.GeneralParameters.FailureSupportMessage))
							.PreBuildTransfer_Lambda([this]
								(UE::Zen::Build::EBuildTransferRequestFlags& RequestFlags)
								{
									RequestFlags = UE::Zen::Build::EBuildTransferRequestFlags::None;
									if (bAppendFiles)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Append;
									}
									if (bCleanDestination)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Clean;
									}
									if (bForceRedownload)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Force;
									}
									else if (bScavenging)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Scavenge;
									}
									if (bVerify)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Verify;
									}
									if (bBoostWorkers)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::BoostWorkers;
									}
								})
							.PreOplogBuildTransfer_Lambda([this]
								(UE::Zen::Build::EBuildTransferRequestFlags& RequestFlags)
								{
									RequestFlags = UE::Zen::Build::EBuildTransferRequestFlags::None;
									// We want oplogs to always download "clean"
									RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Clean;
									if (bForceRedownload)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Force;
									}
									if (bBoostWorkers)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::BoostWorkers;
									}
								})
							.OnBuildTransferStarted_Lambda([this]
								(UE::Zen::Build::FBuildServiceInstance::FBuildTransfer Transfer, FStringView Name, FStringView Platform, FStringView CommitIdentifier)
								{
									// When the user initiates a new download, consider the current (eventual) download failure resolved such that 
									//  the failure state applies to the newly initiated downloads only
									bDownloadFailed = false;
									BuildActivity->AddBuildTransfer(Transfer, Name, Platform, CommitIdentifier);
								})
						]

						+ SWidgetSwitcher::Slot()
						[
							SAssignNew(BuildSelectionBeta, SBuildSelectionBeta)
							.IsActive(InterfaceMode == EInterfaceMode::Beta)
							.ZenServiceInstance(ZenServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
							.BuildServiceInstance(BuildServiceInstanceManager.ToSharedRef(), &UE::Zen::Build::FServiceInstanceManager::GetBuildServiceInstance)
							.FailureSupportMessage(FText::FromString(ToolParameters.GeneralParameters.FailureSupportMessage))
							.PreBuildTransfer_Lambda([this]
								(UE::Zen::Build::EBuildTransferRequestFlags& RequestFlags)
								{
									RequestFlags = UE::Zen::Build::EBuildTransferRequestFlags::None;
									if (bAppendFiles)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Append;
									}
									if (bCleanDestination)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Clean;
									}
									if (bForceRedownload)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Force;
									}
									else if (bScavenging)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Scavenge;
									}
									if (bVerify)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Verify;
									}
									if (bBoostWorkers)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::BoostWorkers;
									}
								})
							.PreOplogBuildTransfer_Lambda([this]
								(UE::Zen::Build::EBuildTransferRequestFlags& RequestFlags)
								{
									RequestFlags = UE::Zen::Build::EBuildTransferRequestFlags::None;
									// We want oplogs to always download "clean"
									RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Clean;
									if (bForceRedownload)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::Force;
									}
									if (bBoostWorkers)
									{
										RequestFlags |= UE::Zen::Build::EBuildTransferRequestFlags::BoostWorkers;
									}
								})
							.OnBuildTransferStarted_Lambda([this]
								(UE::Zen::Build::FBuildServiceInstance::FBuildTransfer Transfer, FStringView Name, FStringView Platform, FStringView CommitIdentifier)
								{
									// When the user initiates a new download, consider the current (eventual) download failure resolved such that 
									//  the failure state applies to the newly initiated downloads only
									bDownloadFailed = false;
									BuildActivity->AddBuildTransfer(Transfer, Name, Platform, CommitIdentifier);
								})
						]
					]

					// Activity panel
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 5.0f, 0.0f)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Bottom)
					[
						SAssignNew(BuildActivity, SBuildActivity)
						.ZenServiceInstance(ZenServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						.BuildServiceInstance(BuildServiceInstanceManager.ToSharedRef(), &UE::Zen::Build::FServiceInstanceManager::GetBuildServiceInstance)
					]
				]
			];

		Slate.AddWindow(Window.ToSharedRef(), true);

		// If the tool was launched with a Url argument, attempt to download or highlight that artifact
		FString Url;
		if (FParse::Value(FCommandLine::Get(), TEXT("-DownloadBuild"), Url))
		{
			UE::Zen::Build::FBuildReference BuildReference;
			if (UE::Zen::Build::TryParseBuildReferenceFromUrl(Url, BuildReference))
			{
				DispatchBuildArtifactAction(
					SBuildSelection::EBuildArtifactAction::HighlightAndDownload,
					BuildReference,
					false);
			}
		}
		else if (FParse::Value(FCommandLine::Get(), TEXT("-GoToBuild"), Url))
		{
			UE::Zen::Build::FBuildReference BuildReference;
			if (UE::Zen::Build::TryParseBuildReferenceFromUrl(Url, BuildReference))
			{
				DispatchBuildArtifactAction(
					SBuildSelection::EBuildArtifactAction::Highlight,
					BuildReference,
					false);
			}
		}

		// Register input pre-processor for paste-to-navigate and global
		// dispatch of CommandList-bound shortcuts (Refresh, GoToBuild, ...).
		TSharedRef<FBuildStorageToolPasteHandler> PasteHandler = MakeShared<FBuildStorageToolPasteHandler>();
		PasteHandler->SetBuildArtifactDispatcher(
			[this](SBuildSelection::EBuildArtifactAction Action, const UE::Zen::Build::FBuildReference& Ref)
			{
				DispatchBuildArtifactAction(Action, Ref);
			});
		PasteHandler->SetCommandList(CommandList);
		Slate.RegisterInputPreProcessor(PasteHandler);

		// Setting focus seems to have to happen after the Window has been added
		Slate.ClearKeyboardFocus(EFocusCause::Cleared);

		double DeltaTime = 0.0;
		double LastTime = FPlatformTime::Seconds();
		const float IdealFrameTime = 1.0f / 60;
		const float BackgroundFrameTime = 1.0f / 4;
		
		// loop until the app is ready to quit
		while (!IsEngineExitRequested())
		{
			BeginExitIfRequested();

			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			Slate.PumpMessages();
			Slate.Tick();

			UpdateTaskbarProgress();

			const float FrameTime = !FPlatformApplicationMisc::IsThisApplicationForeground() && (FPlatformTime::Seconds() - FSlateApplication::Get().GetLastUserInteractionTime()) > 5 ? BackgroundFrameTime : IdealFrameTime;
			FPlatformProcess::Sleep(FMath::Max<float>(0.f, FrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));

			DeltaTime = FPlatformTime::Seconds() - LastTime;
			LastTime = FPlatformTime::Seconds();

			UE::Stats::FStats::AdvanceFrame(false);
			FCoreDelegates::OnEndFrame.Broadcast();

			GFrameCounter++;
		}

		Slate.UnregisterInputPreProcessor(PasteHandler);

		UpdateTaskbarProgress(/*bForceClear = */true);

		// Make sure the window is hidden, because it might take a while for the background thread to finish.
		Window->HideWindow();

		// A sign-in started from the Login Diagnostics window may still be waiting on the user's browser (bounded, since that
		// window signs in with a time limit), and it is using DesktopPlatform and GWarn, both torn down once we return.
		SLoginDiagnostics::WaitForPendingSignIn();
		// Likewise for the Benchmarks window's host-resolution task; its benchmark processes are cancelled when Slate destroys the window.
		SZenBenchmarks::WaitForPendingWork();
	}

private:
	FText GetWindowTitle()
	{
		FText ToolName = LOCTEXT("WindowTitle", "Unreal Build Storage Tool");
#if defined(BUILD_STORAGE_TOOL_CHANGELIST_STRING)
		return FText::Format(LOCTEXT("WindowTitle_VersionFormat", "{0} ({1})"), ToolName, FText::FromString(BUILD_STORAGE_TOOL_CHANGELIST_STRING));
#else
		return ToolName;
#endif
	}

	EAppReturnType::Type OnModalMessageDialog(EAppMsgCategory InMessageCategory, EAppMsgType::Type InMessage, const FText& InText, const FText& InTitle)
	{
		if (IsInGameThread() && FSlateApplication::IsInitialized() && FSlateApplication::Get().CanAddModalWindow())
		{
			return OpenModalMessageDialog_Internal(InMessageCategory, InMessage, InText, InTitle, Window);
		}
		else
		{
			return FPlatformMisc::MessageBoxExt(InMessage, *InText.ToString(), *InTitle.ToString());
		}
	}

	void InstallMessageDialogOverride()
	{
		FCoreDelegates::ModalMessageDialog.BindRaw(this, &FBuildStorageToolApp::OnModalMessageDialog);
	}

	void RemoveMessageDialogOverride()
	{
		FCoreDelegates::ModalMessageDialog.Unbind();
	}

	void ToggleAppendFiles()
	{
		bAppendFiles = !bAppendFiles;
	}

	bool IsAppendFilesSelected()
	{
		return bAppendFiles;
	}

	void ToggleCleanDestination()
	{
		bCleanDestination = !bCleanDestination;
	}

	bool IsCleanDestinationSelected()
	{
		return bCleanDestination;
	}

	void ToggleForceRedownload()
	{
		bForceRedownload = !bForceRedownload;
	}

	bool IsForceRedownloadSelected()
	{
		return bForceRedownload;
	}

	void ToggleScavenging()
	{
		bScavenging = !bScavenging;
	}

	bool CanSelectScavenging()
	{
		return !bForceRedownload;
	}

	bool IsScavengingSelected()
	{
		return bScavenging && !bForceRedownload;
	}

	void ToggleVerify()
	{
		bVerify = !bVerify;
	}

	bool IsVerifySelected()
	{
		return bVerify;
	}

	void ToggleBoostWorkers()
	{
		bBoostWorkers = !bBoostWorkers;
	}

	bool IsBoostWorkersSelected()
	{
		return bBoostWorkers;
	}

	void SetHostOverride(FString InHostOverride)
	{
		HostOverride = InHostOverride;
		// Also push the selection to the build service instance so it applies to build
		// list / list-namespaces / ls commands, not just downloads.
		if (TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstanceManager->GetBuildServiceInstance())
		{
			ServiceInstance->SetHostOverride(HostOverride);
		}
	}

	bool CompareHostOverride(FString InHostOverride) const
	{
		return HostOverride == InHostOverride;
	}

	void SetInterfaceMode(EInterfaceMode InMode)
	{
		if (InterfaceMode == InMode)
		{
			return;
		}

		InterfaceMode = InMode;
		if (SelectionSwitcher.IsValid())
		{
			SelectionSwitcher->SetActiveWidgetIndex(InterfaceMode == EInterfaceMode::Basic ? 0 : 1);
		}

		// Only the shown view queries the build service. Activating a view rebuilds its lists if it missed
		// a refresh while hidden.
		if (BuildSelection.IsValid())
		{
			BuildSelection->SetActive(InterfaceMode == EInterfaceMode::Basic);
		}
		if (BuildSelectionBeta.IsValid())
		{
			// Both views write the same settings keys (Branch, Project, BuildType). The Beta view reloads its
			// selections to pick up what was chosen in the Basic view; the Basic view keeps its own.
			if (InterfaceMode == EInterfaceMode::Beta)
			{
				BuildSelectionBeta->ReloadPersistedSelections();
			}
			BuildSelectionBeta->SetActive(InterfaceMode == EInterfaceMode::Beta);
		}
	}

	bool CompareInterfaceMode(EInterfaceMode InMode) const
	{
		return InterfaceMode == InMode;
	}

	FCriticalSection CriticalSection;
	UE::BuildStorageTool::FMessageListenServer MessageListenServer;
	FSlateApplication& Slate;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWindow> LoginDiagnosticsWindow;
	TWeakPtr<SWindow> BenchmarksWindow;
	TSharedPtr<SNotificationItem> CompileNotification;
	TSharedPtr<UE::Zen::FServiceInstanceManager> ZenServiceInstanceManager;
	TSharedPtr<UE::Zen::Build::FServiceInstanceManager> BuildServiceInstanceManager;
	const FBuildStorageToolParameters& ToolParameters;
	FString HostOverride;
	EInterfaceMode InterfaceMode = EInterfaceMode::Basic;
	bool bAppendFiles = false;
	bool bCleanDestination = false;
	bool bForceRedownload = false;
	bool bScavenging = true;
	bool bVerify = false;
	bool bBoostWorkers = false;

	TSharedPtr<FUICommandList> CommandList;
	std::atomic<bool> bLatentExclusiveOperationActive = false;
	TSharedPtr<SBuildSelection> BuildSelection;
	TSharedPtr<SBuildSelectionBeta> BuildSelectionBeta;
	TSharedPtr<SWidgetSwitcher> SelectionSwitcher;
	TSharedPtr<SBuildActivity> BuildActivity;

	// Latches when a transfer fails and is cleared when a new download is started, so the
	//  taskbar surfaces an error until the user retries or starts another download.
	bool bDownloadFailed = false;
	int32 LastFailedTransferCount = 0;

#if PLATFORM_WINDOWS
	ETaskbarProgressState::Type LastTaskbarState = ETaskbarProgressState::NoProgress;
	uint64 LastTaskbarValue = 0;
#endif // PLATFORM_WINDOWS
};

int BuildStorageToolMain(const TCHAR* CmdLine)
{
	using namespace UE::BuildStorageTool;

	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	// The standalone D3D renderer skips software adapters unless asked, which leaves a machine without a GPU with no adapter to draw on.
	const FString CmdLineWithSoftwareRendering = FString(CmdLine) + TEXT(" -AllowSoftwareRendering");

	// start up the main loop
	GEngineLoop.PreInit(*CmdLineWithSoftwareRendering);

	// Explicitly load the module so its shutdown drains widget tasks.
	FModuleManager::Get().LoadModuleChecked("StorageServerWidgets");

	// ensure that the backlog is enabled
	if(GLog)
	{
		GLog->EnableBacklog(true);
	}

	FSystemWideCriticalSection SystemWideBuildStorageToolCritSec(TEXT("BuildStorageTool"));
	if (!SystemWideBuildStorageToolCritSec.IsValid())
	{
		FString Url;
		if (FParse::Value(FCommandLine::Get(), TEXT("-DownloadBuild"), Url))
		{
			FMessageClient MessageClient;
			MessageClient.Start();

			FUrlMessage UrlMessage;
			UrlMessage.Action = EUrlAction::HighlightAndDownload;
			UrlMessage.Url = Url;
			MessageClient.SendSync(UrlMessage);
		}
		else if (FParse::Value(FCommandLine::Get(), TEXT("-GoToBuild"), Url))
		{
			FMessageClient MessageClient;
			MessageClient.Start();

			FUrlMessage UrlMessage;
			UrlMessage.Action = EUrlAction::Highlight;
			UrlMessage.Url = Url;
			MessageClient.SendSync(UrlMessage);
		}
		return true;
	}
	check(GConfig && GConfig->IsReadyForUse());

	// Initialize high DPI mode
	FSlateApplication::InitHighDPI(true);

	FBuildStorageToolParametersBuilder ParametersBuilder;
	FBuildStorageToolParameters Parameters = ParametersBuilder.Build();
	
	{
		// Create the platform slate application (what FSlateApplication::Get() returns)
		TSharedRef<FSlateApplication> Slate = FSlateApplication::Create(MakeShareable(FPlatformApplicationMisc::CreateApplication()));

		{
			// Initialize renderer
			TSharedRef<FSlateRenderer> SlateRenderer = GetStandardStandaloneRenderer();

			// Try to initialize the renderer. It's possible that we launched when the driver crashed so try a few times before giving up.
			bool bRendererInitialized = Slate->InitializeRenderer(SlateRenderer, true);
			if (!bRendererInitialized)
			{
				// Close down the Slate application
				FSlateApplication::Shutdown();
				return false;
			}

			// Set the normal UE IsEngineExitRequested() when outer frame is closed
			Slate->SetExitRequestedHandler(FSimpleDelegate::CreateStatic(&OnRequestExit));

			// Prepare the custom Slate styles
			FBuildStorageToolStyle::Initialize();

			// Set the icon
			FAppStyle::SetAppStyleSet(FBuildStorageToolStyle::Get());

			// Run the inner application loop
			FBuildStorageToolApp App(Slate.Get(), Parameters);
			App.Run();

			// Clean up the custom styles
			FBuildStorageToolStyle::Shutdown();
		}

		// Close down the Slate application
		FSlateApplication::Shutdown();
	}

	return true;
}

#if PLATFORM_WINDOWS
int WINAPI WinMain(_In_ HINSTANCE hCurrInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nShowCmd)
{
	hInstance = hCurrInstance;
	const FTaskTagScope Scope(ETaskTag::EGameThread);
	return BuildStorageToolMain(GetCommandLineW())? 0 : 1;
}

#elif PLATFORM_LINUX
int UnixMainWrapper(const TCHAR* CommandLine)
{
	const FTaskTagScope Scope(ETaskTag::EGameThread);
	return BuildStorageToolMain(CommandLine) ? 0 : 1;
};
int main(int argc, char* argv[])
{
	return CommonUnixMain(argc, argv, &UnixMainWrapper);
}
#elif PLATFORM_MAC
int32 MacMainWrapper(const TCHAR* CommandLine)
{
	// On Mac the game thread starts with ActiveTaskTag == EStaticInit (thread-local default).
	// FTaskTagScope(EGameThread) constructor would call GetStaticThreadId() from the EStaticInit
	// path, seeding it to the game thread ID. This breaks IsRunningDuringStaticInit() on the
	// main thread during __cxa_finalize_ranges, which needs GetStaticThreadId() to match the
	// main thread. Calling SetTagNone() first skips the EStaticInit path in the constructor,
	// leaving GetStaticThreadId() uninitialized until it is first called from the main thread
	// (in IsRunningDuringStaticInit() during shutdown), where it correctly seeds to main thread ID.
	FTaskTagScope::SetTagNone();
	const FTaskTagScope Scope(ETaskTag::EGameThread);
	return BuildStorageToolMain(CommandLine) ? 0 : 1;
};
int main(int argc, char* argv[])
{
	[MacProgramDelegate mainWithArgc : argc argv : argv programMain : MacMainWrapper programExit : FEngineLoop::AppExit] ;
}
#else
#error "Unsupported platform!"
#endif

#undef LOCTEXT_NAMESPACE
