// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenWidgetTasks.h"

#include "Containers/Queue.h"
#include "CoreGlobals.h"
#include "Experimental/ZenServerInterface.h"
#include "Logging/LogMacros.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogZenWidgetTasks, Log, All);

namespace UE::Zen
{

static FCriticalSection					   TrackedTasksLock;
static TArray<UE::Tasks::FTask>			   TrackedTasks;
static TQueue<FString, EQueueMode::Mpsc>   PendingUrls;
static FTSTicker::FDelegateHandle		   PendingUrlTicker;
// After shutdown's snapshot, the registrar must drain new tasks before their module code unloads.
// Every registrar is Slate UI code on the game thread, the thread that also runs ShutdownModule, so
// a registration cannot interleave with the snapshot; the post-shutdown wait is for safety only.
static bool								   bModuleShutDown = false;

void TrackWidgetTask(const UE::Tasks::FTask& Task)
{
	{
		FScopeLock _(&TrackedTasksLock);
		if (!bModuleShutDown)
		{
			TrackedTasks.RemoveAll([](const UE::Tasks::FTask& Tracked) { return Tracked.IsCompleted(); });
			TrackedTasks.Add(Task);
			return;
		}
	}
	while (!Task.IsCompleted())
	{
		FPlatformProcess::Sleep(0.01f);
	}
}

bool IsWidgetModuleShuttingDown()
{
	FScopeLock _(&TrackedTasksLock);
	return bModuleShutDown;
}

void OpenUrlOnGameThread(FString Url)
{
	FScopeLock _(&TrackedTasksLock);
	if (bModuleShutDown)
	{
		return;
	}
	PendingUrls.Enqueue(MoveTemp(Url));
	if (!PendingUrlTicker.IsValid())
	{
		PendingUrlTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("ZenWidgetUrls"), 0.0f,
			[](float)
			{
				FString Url;
				while (PendingUrls.Dequeue(Url))
				{
					if (!IsEngineExitRequested())
					{
						FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
					}
				}
				// Retire under the producer lock so queued URLs cannot lose their ticker.
				FScopeLock _(&TrackedTasksLock);
				if (!PendingUrls.IsEmpty())
				{
					return true;
				}
				PendingUrlTicker.Reset();
				return false;
			});
	}
}

void OpenLocalServiceUrlAsync(FString PathAndQuery)
{
	// One lookup at a time: clicks while it runs would each spawn a zen process and open a tab.
	static std::atomic<bool> bLookupInFlight{false};
	if (bLookupInFlight.exchange(true))
	{
		UE_LOGF(LogZenWidgetTasks, Display, "A Zen dashboard lookup is already running; ignoring this request until it completes");
		return;
	}
	TrackWidgetTask(UE::Tasks::Launch(TEXT("ZenOpenLocalServiceUrl"),
		[PathAndQuery = MoveTemp(PathAndQuery)]()
		{
			FZenLocalServiceRunContext RunContext;
			uint16					   Port = 0;
			const bool				   bFound = TryGetLocalServiceRunContext(RunContext) && TryGetLocalServicePort(*RunContext.GetDataPath(), Port);
			bLookupInFlight.store(false);
			if (IsEngineExitRequested())
			{
				return;
			}
			if (!bFound)
			{
				UE_LOGF(LogZenWidgetTasks, Display, "Not opening the Zen dashboard: no running local zen server was found");
				return;
			}
			OpenUrlOnGameThread(FString::Printf(TEXT("http://localhost:%u%s"), Port, *PathAndQuery));
		},
		UE::Tasks::ETaskPriority::BackgroundNormal));
}

class FStorageServerWidgetsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FScopeLock _(&TrackedTasksLock);
		bModuleShutDown = false;
	}

	virtual void ShutdownModule() override
	{
		TArray<UE::Tasks::FTask> Pending;
		{
			// Publish shutdown with the snapshot so later registrations cannot escape draining.
			FScopeLock _(&TrackedTasksLock);
			bModuleShutDown = true;
			Pending = MoveTemp(TrackedTasks);
		}
		// Poll instead of Wait: task retraction could run blocking zen calls on the game thread, where they do not abandon.
		for (const UE::Tasks::FTask& Task : Pending)
		{
			while (!Task.IsCompleted())
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}

		FScopeLock _(&TrackedTasksLock);
		if (PendingUrlTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(PendingUrlTicker);
			PendingUrlTicker.Reset();
		}
		PendingUrls.Empty();
	}
};

}

IMPLEMENT_MODULE(UE::Zen::FStorageServerWidgetsModule, StorageServerWidgets);
