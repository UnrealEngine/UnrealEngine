// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Delegates/IDelegateInstance.h"
#include "HAL/PlatformProcess.h"
#include "InputReplayLog.h"
#include "InputReplayMessageEndpoint.h"
#include "InputReplayService.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogInputReplay);

/**
 * Hosts the replay message endpoint for the lifetime of the engine (loaded at
 * PostEngineInit so messaging is already up). The replay service itself is
 * created lazily on first use (console command, message endpoint, or UI), after
 * the platform application exists; module shutdown tears it down.
 */
class FPlayerInputDebuggerReplayModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Same preconditions as the capture service: nothing to record or replay
		// without platform input, and the message endpoint needs task graph support.
		if (IsRunningCommandlet() || IsRunningDedicatedServer() || !FPlatformProcess::SupportsMultithreading())
		{
			return;
		}

		MessageEndpoint = MakeShared<FInputReplayMessageEndpoint>();
		MessageEndpoint->Initialize();

		// Tear the service down before FSlateApplication::Shutdown: an active
		// direct-mode recording wrapper holds a strong ref to the Slate handler
		// it wraps and must not keep the application alive past Slate teardown.
		PreExitHandle = FCoreDelegates::OnPreExit.AddStatic(&FInputReplayService::TearDown);
	}

	virtual void ShutdownModule() override
	{
		if (PreExitHandle.IsValid())
		{
			FCoreDelegates::OnPreExit.Remove(PreExitHandle);
			PreExitHandle.Reset();
		}

		// Shut the endpoint down (which detaches its service delegates) before
		// tearing the service down: the service's destructor fires the streamed-
		// recording End delegate, so its bindings to the endpoint must be gone
		// first. The bindings are weak too, so the ordering is belt-and-suspenders.
		if (MessageEndpoint.IsValid())
		{
			MessageEndpoint->Shutdown();
			MessageEndpoint.Reset();
		}

		FInputReplayService::TearDown();
	}

private:
	TSharedPtr<FInputReplayMessageEndpoint> MessageEndpoint;

	FDelegateHandle PreExitHandle;
};

IMPLEMENT_MODULE(FPlayerInputDebuggerReplayModule, PlayerInputDebuggerReplay)
