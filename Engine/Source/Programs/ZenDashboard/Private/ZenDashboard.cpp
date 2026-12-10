// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenDashboard.h"
#include "Experimental/ZenServerInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "Misc/MessageDialog.h"
#include "Misc/Timespan.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RequiredProgramMainCPPInclude.h"
#include "ZenServiceInstanceManager.h"
#include "SMessageDialog.h"
#include "StandaloneRenderer.h"
#include "SZenBenchmarks.h"
#include "SZenCacheStatistics.h"
#include "SZenCidStoreStatistics.h"
#include "SZenProjectStatistics.h"
#include "SZenServiceStatus.h"
#include "SZenWorkspaces.h"
#include "Async/Async.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "ZenDashboardStyle.h"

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

#define LOCTEXT_NAMESPACE "ZenDashboard"

// UBT omits these macros for engine programs using bTreatAsEngineModule.
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(ZenDashboard, "ZenDashboard");

DEFINE_LOG_CATEGORY_STATIC(LogZenDashboard, Log, All);

// Called from the server-action worker. QueueNotification is thread-safe: it enqueues to a lock-free
// list that the game thread drains on tick, so no Slate widget is touched here.
static void NotifyServerActionFailure(const FText& Message)
{
	if (!IsEngineExitRequested() && FSlateApplication::IsInitialized())
	{
		auto* Info = new FNotificationInfo(Message);
		Info->ExpireDuration = 8.0f;
		FSlateNotificationManager::Get().QueueNotification(Info);
	}
}

static void OnRequestExit()
{
	RequestEngineExit(TEXT("ZenDashboard Closed"));
}

static void HideOnCloseOverride(const TSharedRef<SWindow>& WindowBeingClosed)
{
	WindowBeingClosed->HideWindow();
}

#define UE_ZENDASHBOARD_SYSTRAY 0

#if UE_ZENDASHBOARD_SYSTRAY && PLATFORM_WINDOWS
#define WM_TRAYICON (WM_USER + 1000)

#define CMD_USER 400
#define CMD_SHOWDASHBOARD					(CMD_USER +   1)
#define CMD_STARTZENSERVER					(CMD_USER +   2)
#define CMD_STOPZENSERVER					(CMD_USER +   3)
#define CMD_RESTARTZENSERVER				(CMD_USER +   4)
#define CMD_EXITDASHBOARD					(CMD_USER +   5)
#endif

class FZenDashboardApp
#if UE_ZENDASHBOARD_SYSTRAY && PLATFORM_WINDOWS
	: IWindowsMessageHandler
#endif
{
	FSlateApplication& Slate;
	TSharedPtr<SWindow> Window;
	TSharedPtr<UE::Zen::FServiceInstanceManager> ServiceInstanceManager;
	TSharedPtr<SZenWorkspaces> ZenWorkspacesWidget;
	TWeakPtr<SWindow> BenchmarksWindow;

	// Shared action state avoids capturing an app that may be destroyed before completion.
	TSharedRef<std::atomic<bool>> bLatentExclusiveOperationActive = MakeShared<std::atomic<bool>>(false);

	// Drain before app/task-graph teardown; completion queues game-thread work.
	UE::Tasks::FTask PendingActionTask;

#if UE_ZENDASHBOARD_SYSTRAY && PLATFORM_WINDOWS
	bool ProcessMessage(HWND hwnd, uint32 msg, WPARAM wParam, LPARAM lParam, int32& OutResult) override
	{
		switch (msg)
		{
		case WM_TRAYICON:
			if (LOWORD(lParam) == WM_LBUTTONDBLCLK)
			{
				Window->ShowWindow();
				return true;
			}
			else if (LOWORD(lParam) == WM_RBUTTONUP)
			{
				HMENU Menu = CreatePopupMenu();

				auto AddMenuItem = [Menu](const wchar_t* Text, uint32 Id)
				{
					MENUITEMINFOW MenuItemInfo = {
						sizeof(MenuItemInfo),
						MIIM_TYPE|MIIM_STATE|MIIM_ID,
						MFT_STRING,
						MFS_ENABLED,
						Id,
					};
					MenuItemInfo.dwTypeData = LPWSTR(Text);
					InsertMenuItemW(Menu, 999, true, &MenuItemInfo);
				};

				AddMenuItem(*LOCTEXT("Show_ZenDashboard", "Zen Dashboard").ToString(), CMD_SHOWDASHBOARD);
				AddMenuItem(*LOCTEXT("Start_ZenServer", "Start Zen Server").ToString(), CMD_STARTZENSERVER);
				AddMenuItem(*LOCTEXT("Stop_ZenServer", "Stop Zen Server").ToString(), CMD_STOPZENSERVER);
				AddMenuItem(*LOCTEXT("Restart_ZenServer", "Restart Zen Server").ToString(), CMD_RESTARTZENSERVER);
				AddMenuItem(*LOCTEXT("Exit", "Exit").ToString(), CMD_EXITDASHBOARD);

				POINT MousePos;
				GetCursorPos(&MousePos);
				BOOL Ret = TrackPopupMenu(
					Menu, TPM_RIGHTALIGN|TPM_BOTTOMALIGN,
					MousePos.x, MousePos.y,
					0, hwnd, nullptr);

				DestroyMenu(Menu);
			}
			break;
		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
			case CMD_SHOWDASHBOARD:
				Window->ShowWindow();
				break;
			case CMD_STARTZENSERVER:
				if (CanExecuteExclusiveAction())
				{
					StartZenServer();
				}
				break;
			case CMD_STOPZENSERVER:
				if (CanExecuteExclusiveAction())
				{
					StopZenServer();
				}
				break;
			case CMD_RESTARTZENSERVER:
				if (CanExecuteExclusiveAction())
				{
					RestartZenServer();
				}
				break;
			case CMD_EXITDASHBOARD:
				ExitDashboard();
				break;
			}
			break;
		}

		return false;
	}
#endif

	// Exit must remain available while an action waits; shutdown drains the pending task.
	void ExitDashboard()
	{
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
	}

	bool CanExecuteExclusiveAction()
	{
		return !bLatentExclusiveOperationActive->load();
	}

	// Missing context fails before any verb can log the action.
	static void StartZenServerSync()
	{
		// Queued/restart work must not launch a server as the app exits.
		if (IsEngineExitRequested())
		{
			return;
		}
		UE::Zen::FZenLocalServiceRunContext RunContext;
		if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
		{
			UE_LOGF(LogZenDashboard, Warning, "Cannot start the local zen server: no run context is available");
			return;
		}
		if (!UE::Zen::StartLocalService(RunContext))
		{
			NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenStartFailed", "Could not start Zen Server. See the log for details."));
		}
	}

	// Callers are gated by CanExecuteExclusiveAction, so one action is in flight at a time; invalidate before
	// and after it so panels do not retain stale state.
	void DispatchZenServerAction(const TCHAR* DebugName, TUniqueFunction<void()>&& Action)
	{
		*bLatentExclusiveOperationActive = true;
		ServiceInstanceManager->InvalidateZenServiceInstance();
		PendingActionTask = UE::Tasks::Launch(DebugName,
			[Action = MoveTemp(Action),
			 ActiveFlag = bLatentExclusiveOperationActive,
			 Manager	= ServiceInstanceManager]()
			{
				Action();
				AsyncTask(ENamedThreads::GameThread,
					[ActiveFlag, Manager]()
					{
						Manager->InvalidateZenServiceInstance();
						*ActiveFlag = false;
					});
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
	}

	void StartZenServer()
	{
		DispatchZenServerAction(TEXT("ZenDashboardStart"), [] { StartZenServerSync(); });
	}

	void StopZenServer()
	{
		DispatchZenServerAction(TEXT("ZenDashboardStop"),
			[]
			{
				UE::Zen::FZenLocalServiceRunContext RunContext;
				if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
				{
					UE_LOGF(LogZenDashboard, Warning, "Cannot stop the local zen server: no run context is available");
					NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenStopFailed", "Could not stop Zen Server. See the log for details."));
					return;
				}
				// Only Stop records intent; Restart and Delete must not suppress recovery after failure.
				if (!UE::Zen::StopLocalServiceExplicitly(*RunContext.GetDataPath()))
				{
					NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenStopFailed", "Could not stop Zen Server. See the log for details."));
				}
			});
	}

	void RestartZenServer()
	{
		DispatchZenServerAction(TEXT("ZenDashboardRestart"),
			[]
			{
				// Resolve once so a missing context cannot be misreported as a failed stop.
				UE::Zen::FZenLocalServiceRunContext RunContext;
				if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
				{
					UE_LOGF(LogZenDashboard, Warning, "Cannot restart the local zen server: no run context is available");
					return;
				}
				if (!UE::Zen::StopLocalService(*RunContext.GetDataPath()))
				{
					// Failed stop followed by reuse can make Restart a no-op; report it.
					UE_LOGF(LogZenDashboard, Warning, "Restart could not stop the running server; the start below reuses it, so this restart may be a no-op");
				}
				if (IsEngineExitRequested())
				{
					return;
				}
				if (!UE::Zen::StartLocalService(RunContext))
				{
					NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenRestartFailed", "Could not restart Zen Server. See the log for details."));
				}
			});
	}

	void DeleteDataAndRestartZenServer()
	{
		UE::Zen::FZenLocalServiceRunContext RunContext;
		if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
		{
			UE_LOGF(LogZenDashboard, Warning, "Cannot delete the local zen server data: no run context is available");
			NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenDeleteFailed", "Could not complete Zen Server data deletion. See the log for details."));
			return;
		}

		// Keep action state owned independently of the app across asynchronous legs.
		*bLatentExclusiveOperationActive = true;

		FText Title = LOCTEXT("ConfirmToDeleteZenServerData_Title", "Zen Server Data Delete");
		FText ConfirmMessage = FText::Format(LOCTEXT("ConfirmToDeleteZenServerData", "You are about to delete all local Zen Server data at:\n\n{0}\n\nThis will require you to build or download all data stored there which can take a long time. Are you sure you want to proceed?"),
			FText::FromString(RunContext.GetDataPath()));
		EAppReturnType::Type OkToDelete = OpenModalMessageDialog_Internal(EAppMsgCategory::Warning, EAppMsgType::YesNo, ConfirmMessage, Title, Window);
		// Only Yes authorizes deletion; Escape, close and unavailable dialogs return Cancel.
		if (OkToDelete != EAppReturnType::Yes)
		{
			*bLatentExclusiveOperationActive = false;
			return;
		}

		DispatchZenServerAction(TEXT("DeleteZenDataAndRestart"),
			[DataPath = RunContext.GetDataPath()]()
			{
				// Use the confirmed path; config changes during the dialog must not redirect deletion.
				// Restart even after a failed wipe so the user's server can return.
				if (!UE::Zen::StopLocalServiceAndDeleteData(*DataPath))
				{
					NotifyServerActionFailure(NSLOCTEXT("ZenDashboard", "ZenDeleteFailed", "Could not complete Zen Server data deletion. See the log for details."));
				}
				if (!IsEngineExitRequested())
				{
					StartZenServerSync();
				}
			});
	}

	void LaunchUtilityCommandPrompt()
	{
#if PLATFORM_WINDOWS
		TStringBuilder<128> Args;
		FString UtilityPath = UE::Zen::GetLocalInstallUtilityPath();
		Args << TEXT("/k \"") << UtilityPath << TEXT("\" --help");
		FProcHandle UtilProcHandle = FPlatformProcess::CreateProc(TEXT("cmd.exe"), Args.ToString(), false, false, false, nullptr, 0, *FPaths::GetPath(UtilityPath), nullptr);
		// Nothing waits on this prompt; close the process handle.
		FPlatformProcess::CloseProc(UtilProcHandle);
#else
		// No terminal-launch implementation for Linux/Mac.
#endif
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
				.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
				.DefaultDiskPath(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Benchmark")))
			];

		BenchmarksWindow = NewWindow;
		Slate.AddWindowAsNativeChild(NewWindow, Window.ToSharedRef());
	}

	void RunGC()
	{
		if (TSharedPtr<UE::Zen::FZenServiceInstance> ZenServiceInstance = ServiceInstanceManager->GetZenServiceInstance())
		{
			ZenServiceInstance->RequestGC();
		}
	}

	void RunGCOneWeek()
	{
		if (TSharedPtr<UE::Zen::FZenServiceInstance> ZenServiceInstance = ServiceInstanceManager->GetZenServiceInstance())
		{
			uint32 CacheDuration = static_cast<uint32>(FTimespan::FromDays(7).GetTotalSeconds());
			ZenServiceInstance->RequestGC(nullptr, &CacheDuration);
		}
	}

	void RunGCOneDay()
	{
		if (TSharedPtr<UE::Zen::FZenServiceInstance> ZenServiceInstance = ServiceInstanceManager->GetZenServiceInstance())
		{
			uint32 CacheDuration = static_cast<uint32>(FTimespan::FromDays(1).GetTotalSeconds());
			ZenServiceInstance->RequestGC(nullptr, &CacheDuration);
		}
	}

	TSharedRef< SWidget > MakeMainMenu()
	{
		FMenuBarBuilder MenuBuilder( nullptr );
		{
			MenuBuilder.AddPullDownMenu(
				LOCTEXT( "FileMenu", "File" ),
				LOCTEXT( "FileMenu_ToolTip", "Opens the file menu" ),
				FOnGetContent::CreateRaw( this, &FZenDashboardApp::FillFileMenu ) );

			MenuBuilder.AddPullDownMenu(
				LOCTEXT( "ToolsMenu", "Tools" ),
				LOCTEXT( "ToolsMenu_ToolTip", "Opens the tools menu" ),
				FOnGetContent::CreateRaw( this, &FZenDashboardApp::FillToolsMenu ) );
		}

		TSharedRef< SWidget > MenuBarWidget = MenuBuilder.MakeWidget();
		MenuBarWidget->SetVisibility( EVisibility::Visible ); // Explicit visibility is needed for the macOS menu bar.

		return MenuBarWidget;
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
			LOCTEXT("Exit_ToolTip", "Exits the Zen Dashboard"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw( this, &FZenDashboardApp::ExitDashboard )
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> FillToolsMenu()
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

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("ServiceControls", "Service controls"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("Start_ZenServer", "Start Zen Server"),
				LOCTEXT("Start_ZenServer_ToolTip", "Ensures ZenServer is started"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::StartZenServer),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
			MenuBuilder.AddMenuEntry(
				LOCTEXT("Stop_ZenServer", "Stop Zen Server"),
				LOCTEXT("Stop_ZenServer_ToolTip", "Ensures ZenServer is stopped"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::StopZenServer),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
			MenuBuilder.AddMenuEntry(
				LOCTEXT("Restart_ZenServer", "Restart Zen Server"),
				LOCTEXT("Restart_ZenServer_ToolTip", "Stops ZenServer if it is running then ensures it is running"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::RestartZenServer),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);

			MenuBuilder.AddWrapperSubMenu(LOCTEXT("Advanced", "Advanced"), LOCTEXT("Advanced_ToolTip", "Advanced service control commands"),
				FOnGetContent::CreateLambda([this]() -> TSharedRef<SWidget>
					{
						const bool bCloseSelfOnly = false;
						const bool bSearchable = false;
						const bool bRecursivelySearchable = false;

						FMenuBuilder SubMenuBuilder(true,
							nullptr,
							TSharedPtr<FExtender>(),
							bCloseSelfOnly,
							&FCoreStyle::Get(),
							bSearchable,
							NAME_None,
							bRecursivelySearchable);

						SubMenuBuilder.AddMenuEntry(
							LOCTEXT("DeleteDataAndRestart_ZenServer", "Delete data and restart Zen Server"),
							LOCTEXT("DeleteDataAndRestart_ZenServer_ToolTip", "Stops ZenServer if it is running, deletes ALL of its data, then starts it from a blank state"),
							FSlateIcon(),
							FUIAction(
								FExecuteAction::CreateRaw(this, &FZenDashboardApp::DeleteDataAndRestartZenServer),
								FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
							),
							NAME_None,
							EUserInterfaceActionType::Button
						);

						return SubMenuBuilder.MakeWidget();
					})
				, FSlateIcon()
			);
		}
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("Debug", "Debug"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("LaunchUtilityCommandPrompt", "Launch utility command prompt"),
				LOCTEXT("LaunchUtilityCommandPrompt_ToolTip", "Launches command prompt for issuing zen server specific commands"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::LaunchUtilityCommandPrompt),
					FCanExecuteAction()
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
			MenuBuilder.AddMenuEntry(
				LOCTEXT("OpenBenchmarks", "Open benchmarks"),
				LOCTEXT("OpenBenchmarks_ToolTip", "Runs the zen utility's network and disk benchmarks and shows their output"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::OpenBenchmarks),
					FCanExecuteAction()
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("Workspace", "Workspace"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("ManageWorkspaces", "Manage workspaces"),
				LOCTEXT("ManageWorkspaces_ToolTip", "Manage Zen workspaces: list, create, delete"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::LaunchUtilityCommandPrompt),
					FCanExecuteAction()
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("Disk", "Disk"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("FreeUnusedDiskSpace", "Free unused disk space"),
				LOCTEXT("FreeUnusedDiskSpace_ToolTip", "Frees unused disk space by running a garbage collection process"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::RunGC),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("FreeUnusedDiskSpaceOneWeek", "Free unused disk space (1 week age limit)"),
				LOCTEXT("FreeUnusedDiskSpaceOneWeek_ToolTip", "Frees unused disk space by running a garbage collection process, only keeps data that was used in the past week"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::RunGCOneWeek),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("FreeUnusedDiskSpaceOneDay", "Free unused disk space (1 day age limit)"),
				LOCTEXT("FreeUnusedDiskSpaceOneDay_ToolTip", "Frees unused disk space by running a garbage collection process, only keeps data that was used in the past day"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateRaw(this, &FZenDashboardApp::RunGCOneDay),
					FCanExecuteAction::CreateRaw(this, &FZenDashboardApp::CanExecuteExclusiveAction)
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}
		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

public:
	FZenDashboardApp(FSlateApplication& InSlate)
		: Slate(InSlate)
	{
		ServiceInstanceManager = MakeShared<UE::Zen::FServiceInstanceManager>();
		InstallMessageDialogOverride();
	}

	virtual ~FZenDashboardApp()
	{
		RemoveMessageDialogOverride();
	}

	void Run()
	{
		const bool bSystemTrayMode = !!UE_ZENDASHBOARD_SYSTRAY && !!PLATFORM_WINDOWS;
		const bool bShowWindow = !(FParse::Param(FCommandLine::Get(), TEXT("Minimized")) && bSystemTrayMode);
		
		Window =
			SNew(SWindow)
			.Title(GetWindowTitle())
			.ClientSize(FVector2f(384.0f, 128.0f))
			.ActivationPolicy(EWindowActivationPolicy::Always)
			.SizingRule(ESizingRule::Autosized)
			.IsTopmostWindow(false)
			.FocusWhenFirstShown(false)
			.SupportsMaximize(false)
			.SupportsMinimize(true)
			.HasCloseButton(true);

		TSharedPtr<SWidget> WindowContent = CreateWindowContent();
		Window->SetContent(WindowContent.ToSharedRef());

		if (bSystemTrayMode)
		{
			Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateStatic(&HideOnCloseOverride));
		}

		Slate.AddWindow(Window.ToSharedRef(), bShowWindow);

		// Focus requires an already-added window.
		Slate.ClearKeyboardFocus(EFocusCause::Cleared);

#if UE_ZENDASHBOARD_SYSTRAY && PLATFORM_WINDOWS
		if (bSystemTrayMode)
		{
			((FWindowsApplication*)Slate.Get().GetPlatformApplication().Get())->AddMessageHandler(*this);

			NOTIFYICONDATAW NotifyIconData;
			memset(&NotifyIconData, 0, sizeof(NotifyIconData));
			NotifyIconData.cbSize = sizeof(NotifyIconData);
			NotifyIconData.hWnd = (HWND)Window->GetNativeWindow()->GetOSWindowHandle();
			NotifyIconData.uID = 0;
			NotifyIconData.uCallbackMessage = WM_USER + 1000;
			NotifyIconData.uFlags = NIF_ICON | NIF_MESSAGE;
			NotifyIconData.hIcon = ::LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCE(IDICON_UEGame));
			Shell_NotifyIcon(NIM_ADD, &NotifyIconData);
		}
#endif
		double DeltaTime = 0.0;
		double LastTime = FPlatformTime::Seconds();
		const float IdealFrameTime = 1.0f / 60;
		const float BackgroundFrameTime = 1.0f / 4;

		while (!IsEngineExitRequested())
		{
			BeginExitIfRequested();

			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			Slate.PumpMessages();
			Slate.Tick();

			const float FrameTime = !FPlatformApplicationMisc::IsThisApplicationForeground() && (FPlatformTime::Seconds() - FSlateApplication::Get().GetLastUserInteractionTime()) > 5 ? BackgroundFrameTime : IdealFrameTime;
			FPlatformProcess::Sleep(FMath::Max<float>(0.f, FrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));

			DeltaTime = FPlatformTime::Seconds() - LastTime;
			LastTime = FPlatformTime::Seconds();

			UE::Stats::FStats::AdvanceFrame(false);
			FCoreDelegates::OnEndFrame.Broadcast();

			GFrameCounter++;
		}

#if UE_ZENDASHBOARD_SYSTRAY && PLATFORM_WINDOWS
		if (bSystemTrayMode)
		{
			memset(&NotifyIconData, 0, sizeof(NotifyIconData));
			NotifyIconData.cbSize = sizeof(NotifyIconData);
			NotifyIconData.uID = 0;
			NotifyIconData.hWnd = (HWND)Window->GetNativeWindow()->GetOSWindowHandle();
			Shell_NotifyIcon(NIM_DELETE, &NotifyIconData);
		}
#endif

		// Hide the window before potentially slow background shutdown.
		Window->HideWindow();

		// Drain while the task graph and app can still process completion callbacks.
		// Poll instead of Wait: task retraction could run non-abandoning zen calls on the game thread.
		if (PendingActionTask.IsValid())
		{
			while (!PendingActionTask.IsCompleted())
			{
				FPlatformProcess::Sleep(0.01f);
			}
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}

		// Host-lookup workers must finish before their dependent modules unload.
		SZenBenchmarks::WaitForPendingWork();
	}

private:
	FText GetWindowTitle()
	{
		return LOCTEXT("WindowTitle", "Unreal Zen Dashboard");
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
		FCoreDelegates::ModalMessageDialog.BindRaw(this, &FZenDashboardApp::OnModalMessageDialog);
	}

	void RemoveMessageDialogOverride()
	{
		FCoreDelegates::ModalMessageDialog.Unbind();
	}

	TSharedPtr<SWidget> CreateWindowContent()
	{
		TSharedPtr<SWidget> WindowContent = 
			SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("ToolPanel.GroupBorder"))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						MakeMainMenu()
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Top)
					[
						SNew(SZenServiceStatus)
						.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						.ObservedServerState(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetObservedState)
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Top)
					[
						SNew(SHorizontalBox)

						+SHorizontalBox::Slot()
						.AutoWidth()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Top)
						[
							SNew(SZenCacheStatistics)
							.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						]

						+SHorizontalBox::Slot()
						.AutoWidth()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Top)
						[
							SNew(SZenProjectStatistics)
							.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						]

						+SHorizontalBox::Slot()
						.AutoWidth()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Top)
						[
							SNew(SZenCidStoreStatistics)
							.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						]
					]

					+ SVerticalBox::Slot()
					.MaxHeight(300)
					.Padding(4.f, 10.f, 4.f, 0.f)
					.FillHeight(1.0f)
					.VAlign(VAlign_Top)
					[
						SAssignNew(ZenWorkspacesWidget, SZenWorkspaces)
						.ZenServiceInstance(ServiceInstanceManager.ToSharedRef(), &UE::Zen::FServiceInstanceManager::GetZenServiceInstance)
						.UpdateFrequency(5.f)
						.Visibility_Lambda([this]() -> EVisibility
						{
							static double LastTime = FPlatformTime::Seconds();
							const double CurrentTime = FPlatformTime::Seconds();
							const double DeltaTime = CurrentTime - LastTime;
							LastTime = CurrentTime;

							bool bShow = false;
							// The getter may drop its instance between calls; retain one result.
							if (TSharedPtr<UE::Zen::FZenServiceInstance> ZenServiceInstance = ServiceInstanceManager->GetZenServiceInstance();
								ZenServiceInstance.IsValid() && ZenServiceInstance->IsServiceRunning())
							{
								ZenWorkspacesWidget->UpdateWorkspaces(DeltaTime);
								bShow = ZenWorkspacesWidget->GetWorkspaceCount() > 0;
							}
							
							return bShow ? EVisibility::Visible : EVisibility::Collapsed;
						})
					]
				];

		return WindowContent;
	}
};

int ZenDashboardMain(const TCHAR* CmdLine)
{
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};
	
	const FTaskTagScope Scope(ETaskTag::EGameThread);

	GEngineLoop.PreInit(CmdLine);

	// Explicitly load the module so its shutdown drains widget tasks.
	FModuleManager::Get().LoadModuleChecked("StorageServerWidgets");

	FSystemWideCriticalSection SystemWideZenDashboardCritSec(TEXT("ZenDashboard"));
	if (!SystemWideZenDashboardCritSec.IsValid())
	{
		return true;
	}
	check(GConfig && GConfig->IsReadyForUse());

	FSlateApplication::InitHighDPI(true);

	{
		TSharedRef<FSlateApplication> Slate = FSlateApplication::Create(MakeShareable(FPlatformApplicationMisc::CreateApplication()));

		{
			TSharedRef<FSlateRenderer> SlateRenderer = GetStandardStandaloneRenderer();

			// Renderer startup can fail transiently after a driver crash.
			bool bRendererInitialized = Slate->InitializeRenderer(SlateRenderer, true);
			if (!bRendererInitialized)
			{
				FSlateApplication::Shutdown();
				return false;
			}

			Slate->SetExitRequestedHandler(FSimpleDelegate::CreateStatic(&OnRequestExit));

			FZenDashboardStyle::Initialize();

			FAppStyle::SetAppStyleSet(FZenDashboardStyle::Get());

			FZenDashboardApp App(Slate.Get());
			App.Run();

			FZenDashboardStyle::Shutdown();
		}

		FSlateApplication::Shutdown();
	}

	return true;
}

#if PLATFORM_WINDOWS
int WINAPI WinMain(_In_ HINSTANCE hCurrInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nShowCmd)
{
	hInstance = hCurrInstance;
	return ZenDashboardMain(GetCommandLineW())? 0 : 1;
}

#elif PLATFORM_LINUX
int main(int argc, char* argv[])
{
	return CommonUnixMain(argc, argv, &ZenDashboardMain);
}
#elif PLATFORM_MAC
int main(int argc, char* argv[])
{
	[MacProgramDelegate mainWithArgc : argc argv : argv programMain : ZenDashboardMain programExit : FEngineLoop::AppExit] ;
}
#else
#error "Unsupported platform!"
#endif

#undef LOCTEXT_NAMESPACE
