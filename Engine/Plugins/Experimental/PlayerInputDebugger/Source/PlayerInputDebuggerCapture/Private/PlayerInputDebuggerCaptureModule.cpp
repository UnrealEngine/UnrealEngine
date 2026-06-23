// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputDebugCaptureService.h"

#include "HAL/PlatformProcess.h"
#include "Misc/CoreMisc.h"
#include "Modules/ModuleManager.h"

/**
 * Hosts the capture service for the lifetime of the engine. Loaded at
 * PostEngineInit so messaging (and the optional UdpMessaging transport) is
 * already up. The service itself stays dormant until a debugger tool
 * subscribes, so enabling this plugin has no measurable runtime cost.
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
	}

	virtual void ShutdownModule() override
	{
		if (CaptureService.IsValid())
		{
			CaptureService->Shutdown();
			CaptureService.Reset();
		}
	}

private:
	TSharedPtr<FInputDebugCaptureService> CaptureService;
};

IMPLEMENT_MODULE(FPlayerInputDebuggerCaptureModule, PlayerInputDebuggerCapture);
