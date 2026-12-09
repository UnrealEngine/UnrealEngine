// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugCaptureService.h"

#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "INetworkMessagingExtension.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebuggerCapture, Log, All);

namespace UE::PlayerInputDebugger::Private
{
	// UdpMessaging only registers its extension when its own startup gate (-Messaging or
	// EnabledByDefault) passed, so a registered, enabled extension means a transport is already up.
	static bool IsNetworkMessagingRunning()
	{
		IModularFeatures::FScopedLockModularFeatureList ScopedLock;
		const TArray<INetworkMessagingExtension*> Extensions =
			IModularFeatures::Get().GetModularFeatureImplementations<INetworkMessagingExtension>(INetworkMessagingExtension::ModularFeatureName);
		for (const INetworkMessagingExtension* Extension : Extensions)
		{
			if (Extension->IsSupportEnabled())
			{
				return true;
			}
		}
		return false;
	}
}

/**
 * Hosts the capture service for the lifetime of the engine. Loaded at
 * PostEngineInit so messaging (and the optional UdpMessaging transport) is
 * already up. The service itself stays dormant until a debugger tool
 * subscribes, so enabling this plugin has no measurable runtime cost.
 *
 * Launch with -PlayerInputDebugger, or run PlayerInputDebugger.StartMessaging in a
 * running instance's console, to also start the UDP messaging transport, which is
 * all an instance needs to be discovered, inspected and recorded.
 */
class FPlayerInputDebuggerCaptureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Input debugging is meaningless without local players, and the message
		// endpoint needs task graph support.
		if (IsRunningCommandlet() || IsRunningDedicatedServer() || !FPlatformProcess::SupportsMultithreading())
		{
			return;
		}

		CaptureService = MakeShared<FInputDebugCaptureService>();
		CaptureService->Initialize();

		// Registered here rather than statically so it exists only where the capture service does.
		StartMessagingCommand = IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("PlayerInputDebugger.StartMessaging"),
			TEXT("Starts UDP messaging if it is not already running, so the Player Input Debugger can discover, inspect and record this instance.\n")
			TEXT("The runtime equivalent of launching with -PlayerInputDebugger."),
			FConsoleCommandDelegate::CreateRaw(this, &FPlayerInputDebuggerCaptureModule::StartNetworkMessaging, TEXT("PlayerInputDebugger.StartMessaging")),
			ECVF_Default);

		if (FParse::Param(FCommandLine::Get(), TEXT("PlayerInputDebugger")))
		{
			StartNetworkMessaging(TEXT("-PlayerInputDebugger"));
		}
	}

	virtual void ShutdownModule() override
	{
		if (StartMessagingCommand)
		{
			IConsoleManager::Get().UnregisterConsoleObject(StartMessagingCommand);
			StartMessagingCommand = nullptr;
		}

		if (CaptureService.IsValid())
		{
			CaptureService->Shutdown();
			CaptureService.Reset();
		}
	}

private:
	/**
	 * Starts the UDP messaging transport for processes launched without -Messaging (Source names
	 * the trigger, for the log). UdpMessaging loads at PreDefault, before this module, and skips
	 * its startup when not enabled; its console handler still brings the bridge up afterwards.
	 */
	void StartNetworkMessaging(const TCHAR* Source)
	{
		// A bridge started through the console handler never registers the messaging extension,
		// so IsNetworkMessagingRunning() cannot see it. Running RESTART again would tear down the
		// bridge, and with it any connected debugger session.
		if (bStartedNetworkMessaging || UE::PlayerInputDebugger::Private::IsNetworkMessagingRunning())
		{
			UE_LOGF(LogPlayerInputDebuggerCapture, Log, "%ls: network messaging already running; the Player Input Debugger can discover this instance.", Source);
			return;
		}

		if (FSelfRegisteringExec::StaticExec(nullptr, TEXT("UDPMESSAGING RESTART"), *GLog))
		{
			bStartedNetworkMessaging = true;
			UE_LOGF(LogPlayerInputDebuggerCapture, Log, "%ls: started UDP messaging so the Player Input Debugger can discover this instance.", Source);
		}
		else
		{
			UE_LOGF(LogPlayerInputDebuggerCapture, Warning, "%ls: UDP messaging is unavailable (UdpMessaging plugin not loaded), so this instance cannot be discovered.", Source);
		}
	}

	TSharedPtr<FInputDebugCaptureService> CaptureService;

	IConsoleObject* StartMessagingCommand = nullptr;

	bool bStartedNetworkMessaging = false;
};

IMPLEMENT_MODULE(FPlayerInputDebuggerCaptureModule, PlayerInputDebuggerCapture);
