// Copyright Epic Games, Inc. All Rights Reserved.
// Wasm.LaunchOn, the editor's own "Launch on Wasm" (Platforms > Wasm / the Launch drop-down) as a console
// command, so scripts and agents can run it headless and read the result:
//
//   Wasm.LaunchOn [Wasm@<device>] [-ServeSeconds=N] [-NoBrowser] [-Exit]
//
// It logs whether the Platforms menu offers Wasm (the same tests as TurnkeySupport's platform list), the devices, then
// calls UEditorEngine::RequestPlaySession with the device as the launcher target: the editor builds its launcher profile and
// runs UAT BuildCookRun (build, cook, stage, -run: RunClient serves the stage and opens the browser), exactly as the menu
// does. -ServeSeconds and -NoBrowser reach UAT's RunClient as UE59_WASM_SERVE_SECONDS / UE59_WASM_NO_BROWSER (UAT inherits
// the editor's environment; the launcher has no field for platform switches). The end is logged as
// "Wasm LAUNCH DONE <ok|failed|canceled> code=<n> seconds=<s>"; -Exit then closes the editor with that code.

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "HAL/IConsoleManager.h"
#include "Containers/Ticker.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/Parse.h"
#include "Interfaces/IProjectManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/TargetDeviceId.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "PlayInEditorDataTypes.h"
#include "ILauncherWorker.h"
#include "ITargetDeviceProxy.h"
#include "ITargetDeviceProxyManager.h"
#include "ITargetDeviceServicesModule.h"
#include "Misc/Optional.h"
#include "Async/Async.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmLaunch, Log, All);

namespace UE::WasmPlatformEditor
{
	/** Logs the Platforms menu's verdict for Wasm (TurnkeySupportModule.cpp's platform list tests) and the launch devices */
	static bool LogMenuAndDevices()
	{
		const FName Name(TEXT("Wasm"));
		const FDataDrivenPlatformInfo* Info = FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Find(Name);
		const bool bKnown = Info != nullptr;
		const bool bEnabled = bKnown && !Info->bIsFakePlatform && Info->bEnabledForUse;
		const bool bHidden = FDataDrivenPlatformInfoRegistry::IsPlatformHiddenFromUI(Name);
		const bool bCompiled = FDataDrivenPlatformInfoRegistry::HasCompiledSupportForPlatform(Name, FDataDrivenPlatformInfoRegistry::EPlatformNameType::Ini);
		FProjectStatus Status;
		const bool bProject = !IProjectManager::Get().QueryStatusForCurrentProject(Status) || Status.IsTargetPlatformSupported(Name);
		const bool bShown = bEnabled && !bHidden && bCompiled && bProject;
		UE_LOGF(LogWasmLaunch, Display, "Wasm MENU: %ls (ddpi=%d enabled=%d hidden=%d compiled=%d project=%d)", bShown ? TEXT("shown") : TEXT("not shown"),
			bKnown, bEnabled, bHidden, bCompiled, bProject);
		if (ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Wasm")))
		{
			TArray<ITargetDevicePtr> Devices;
			Platform->GetAllDevices(Devices);
			const ITargetDevicePtr DefaultDevice = Platform->GetDefaultDevice();
			for (const ITargetDevicePtr& Device : Devices)
			{
				if (Device.IsValid())
				{
					UE_LOGF(LogWasmLaunch, Display, "Wasm DEVICE: %ls (%ls)%ls", *Device->GetId().ToString(), *Device->GetName(), Device == DefaultDevice ? TEXT(" default") : TEXT(""));
				}
			}
		}
		else
		{
			UE_LOGF(LogWasmLaunch, Error, "Wasm DEVICE: the Wasm target platform is not loaded");
		}
		return bShown;
	}

	class FLaunch
	{
	public:
		bool bExit = false;
		double Start = 0;
		bool bBound = false;
		bool bDone = false;
		FTSTicker::FDelegateHandle Ticker;
		// the worker that existed before this launch (a menu Launch On earlier in the session): never bound
		const ILauncherWorker* Previous = nullptr;
		// each LaunchOn call; a worker's late callbacks from an earlier call are ignored
		int32 Generation = 0;
		// The play session, sent once the device has a proxy: the launcher passes UAT -device= only for a device whose proxy it
		// finds, and proxies are discovered over the message bus a few seconds after start-up, so a launch from -ExecCmds
		// would otherwise run on the default browser
		TOptional<FRequestPlaySessionParams> PendingRequest;
		FString PendingDeviceId;

		void Reset()
		{
			if (Ticker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
				Ticker.Reset();
			}
			bExit = false;
			bBound = false;
			bDone = false;
			PendingRequest.Reset();
			PendingDeviceId.Reset();
			++Generation;
			Previous = GEditor ? GEditor->LauncherWorker.Get() : nullptr;
		}

		// the worker broadcasts from its own thread: finish on the game thread
		void FinishOnGameThread(int32 Gen, const TCHAR* What, int32 Code)
		{
			AsyncTask(ENamedThreads::GameThread, [this, Gen, What, Code]()
			{
				if (Gen == Generation)
				{
					Finish(What, Code);
				}
			});
		}

		void Finish(const TCHAR* What, int32 Code)
		{
			if (bDone)
			{
				return;
			}
			bDone = true;
			UE_LOGF(LogWasmLaunch, Display, "Wasm LAUNCH DONE %ls code=%d seconds=%.1f", What, Code, FPlatformTime::Seconds() - Start);
			if (bExit)
			{
				// forced, so the process exit code is the launch's (a normal editor shutdown returns 0)
				GLog->Flush();
				FPlatformMisc::RequestExitWithStatus(true, (uint8)FMath::Clamp(Code, 0, 255), TEXT("Wasm.LaunchOn"));
			}
		}

		bool Tick(float)
		{
			if (bDone)
			{
				return false;
			}
			if (PendingRequest.IsSet())
			{
				const double Waited = FPlatformTime::Seconds() - Start;
				const bool bHasProxy = FModuleManager::LoadModuleChecked<ITargetDeviceServicesModule>(TEXT("TargetDeviceServices"))
					.GetDeviceProxyManager()->FindProxyDeviceForTargetDevice(PendingDeviceId).IsValid();
				if (!bHasProxy && Waited < 30.0)
				{
					return true;
				}
				if (bHasProxy)
				{
					UE_LOGF(LogWasmLaunch, Display, "Wasm LAUNCH DEVICE %ls found after %.1f s", *PendingDeviceId, Waited);
				}
				else
				{
					UE_LOGF(LogWasmLaunch, Warning, "Wasm LAUNCH: no device proxy for %ls after 30 s; UAT gets no -device= and opens the default browser", *PendingDeviceId);
				}
				if (GEditor)
				{
					GEditor->CancelPlayingViaLauncher();
					GEditor->RequestPlaySession(PendingRequest.GetValue());
				}
				PendingRequest.Reset();
				Start = FPlatformTime::Seconds();
				return true;
			}
			if (!bBound && GEditor && GEditor->LauncherWorker.IsValid() && GEditor->LauncherWorker.Get() != Previous)
			{
				bBound = true;
				TSharedPtr<ILauncherWorker> Worker = GEditor->LauncherWorker;
				const int32 Gen = Generation;
				Worker->OnStageCompleted().AddLambda([](const FString& Stage, double Seconds)
				{
					UE_LOGF(LogWasmLaunch, Display, "Wasm LAUNCH STAGE %ls %.1f s", *Stage, Seconds);
				});
				Worker->OnCompleted().AddLambda([this, Gen](bool bSucceeded, double, int32 ErrorCode)
				{
					FinishOnGameThread(Gen, bSucceeded ? TEXT("ok") : TEXT("failed"), bSucceeded ? 0 : (ErrorCode ? ErrorCode : 1));
				});
				Worker->OnCanceled().AddLambda([this, Gen](double)
				{
					FinishOnGameThread(Gen, TEXT("canceled"), 130);
				});
				const ELauncherWorkerStatus::Type Status = Worker->GetStatus();
				if (Status == ELauncherWorkerStatus::Completed || Status == ELauncherWorkerStatus::Canceled)
				{
					// it ended between two ticks, before the callbacks were bound: the result is unknown, so report a failure
					UE_LOGF(LogWasmLaunch, Error, "Wasm LAUNCH: the launcher session ended before it could be watched");
					Finish(Status == ELauncherWorkerStatus::Canceled ? TEXT("canceled") : TEXT("failed"), Status == ELauncherWorkerStatus::Canceled ? 130 : 1);
					return false;
				}
				UE_LOGF(LogWasmLaunch, Display, "Wasm LAUNCH STARTED (launcher worker running)");
			}
			if (!bBound && FPlatformTime::Seconds() - Start > 120)
			{
				UE_LOGF(LogWasmLaunch, Error, "Wasm LAUNCH: the editor started no launcher session within 120 s");
				Finish(TEXT("failed"), 1);
				return false;
			}
			return !bDone;
		}
	};

	static FLaunch GLaunch;

	static void LaunchOn(const TArray<FString>& Args)
	{
		// a second call starts clean: bDone/bBound/bExit from an earlier launch would end it at once
		GLaunch.Reset();
		FString DeviceId = TEXT("Wasm@LocalBrowser");
		FString Serve, Line;
		bool bNoBrowser = false;
		for (const FString& Arg : Args)
		{
			if (Arg.StartsWith(TEXT("Wasm@")))
			{
				DeviceId = Arg;
			}
			else if (FParse::Value(*Arg, TEXT("-ServeSeconds="), Serve))
			{
			}
			else if (Arg.Equals(TEXT("-NoBrowser"), ESearchCase::IgnoreCase))
			{
				bNoBrowser = true;
			}
			else if (Arg.Equals(TEXT("-Exit"), ESearchCase::IgnoreCase))
			{
				GLaunch.bExit = true;
			}
			else
			{
				UE_LOGF(LogWasmLaunch, Warning, "Wasm.LaunchOn: unknown argument %ls", *Arg);
			}
		}
		GLaunch.Start = FPlatformTime::Seconds();
		const bool bShown = LogMenuAndDevices();
		// Refuse before any play session when the target platform is not loaded (no SDK found) or lacks the device: the
		// launcher would otherwise cook in the editor for a platform it cannot launch on
		const ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Wasm"));
		if (!Platform)
		{
			UE_LOGF(LogWasmLaunch, Error, "Wasm.LaunchOn: the Wasm target platform is not loaded: install emscripten 6.0.10 and set WASM_EMSDK_ROOT");
			GLaunch.Finish(TEXT("failed"), 1);
			return;
		}
		{
			TArray<ITargetDevicePtr> Devices;
			Platform->GetAllDevices(Devices);
			const bool bHasDevice = Devices.ContainsByPredicate([&DeviceId](const ITargetDevicePtr& Device)
			{
				return Device.IsValid() && Device->GetId().ToString().Equals(DeviceId, ESearchCase::IgnoreCase);
			});
			if (!bHasDevice)
			{
				UE_LOGF(LogWasmLaunch, Error, "Wasm.LaunchOn: the Wasm target platform has no device %ls", *DeviceId);
				GLaunch.Finish(TEXT("failed"), 1);
				return;
			}
		}
		if (!GEditor || !bShown)
		{
			UE_LOGF(LogWasmLaunch, Error, "Wasm.LaunchOn: %ls", !GEditor ? TEXT("needs the editor (not a commandlet)") : TEXT("the Platforms menu would not offer Wasm"));
			GLaunch.Finish(TEXT("failed"), 1);
			return;
		}
		// set or cleared on every call, so one scripted launch's switches do not stick to later ones (
		// RunClient reads an empty value as absent)
		FPlatformMisc::SetEnvironmentVar(TEXT("UE59_WASM_SERVE_SECONDS"), *Serve);
		FPlatformMisc::SetEnvironmentVar(TEXT("UE59_WASM_NO_BROWSER"), bNoBrowser ? TEXT("1") : TEXT(""));
		// As the Launch menu does (TurnkeyEditorSupport.cpp LaunchRunningMap without the Turnkey SDK pre-check): a launcher
		// session on the device; the editor starts it on its next tick
		FRequestPlaySessionParams::FLauncherDeviceInfo Device;
		Device.DeviceId = DeviceId;
		Device.DeviceName = DeviceId.Mid(DeviceId.Find(TEXT("@")) + 1);
		Device.bUpdateDeviceFlash = false;
		FRequestPlaySessionParams Params;
		Params.SessionDestination = EPlaySessionDestinationType::Launcher;
		Params.LauncherTargetDevice = Device;
		UE_LOGF(LogWasmLaunch, Display, "Wasm LAUNCH ON %ls (the editor's Launch On: RequestPlaySession with a launcher device)", *DeviceId);
		GLaunch.PendingRequest = Params;
		GLaunch.PendingDeviceId = DeviceId;
		GLaunch.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(&GLaunch, &FLaunch::Tick), 0.5f);
	}
}

class FWasmPlatformEditorModule : public IModuleInterface
{
	IConsoleObject* Command = nullptr;

public:
	virtual void StartupModule() override
	{
		Command = IConsoleManager::Get().RegisterConsoleCommand(TEXT("Wasm.LaunchOn"),
			TEXT("The editor's Launch On for Wasm, scriptable: Wasm.LaunchOn [Wasm@<device>] [-ServeSeconds=N] [-NoBrowser] [-Exit]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&UE::WasmPlatformEditor::LaunchOn), ECVF_Default);
	}

	virtual void ShutdownModule() override
	{
		if (Command)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Command);
			Command = nullptr;
		}
	}
};

IMPLEMENT_MODULE(FWasmPlatformEditorModule, WasmPlatformEditor);
