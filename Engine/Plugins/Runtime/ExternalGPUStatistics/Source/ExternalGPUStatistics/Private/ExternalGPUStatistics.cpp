// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"

#include "Modules/ModuleManager.h"
#include "IExternalGPUStatistics.h"
#include "RHI.h"
#include "MultiGPU.h"
#include "RenderingThread.h"
#include "Async/AsyncWork.h"
#include "Templates/Atomic.h"
#include "Misc/App.h"
#include "Misc/ScopeLock.h"
#include "GpuClocker.h"
#include "TimerManager.h"

namespace {
	
static TAutoConsoleVariable<int32> CVarGPUStatisticsEnable(
	TEXT("r.GPUStatistics"), 1,
	TEXT("Whether to enable RHIGetGPUUsage(). (enabled by default)\n"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarPerProcessGPUStatisticsEnable(
	TEXT("r.GPUStatisticsPerProcess"), 1,
	TEXT("Whether to enable RHIGetGPUUsage() gathering per process information. (disabled by default)\n"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarGPUStatisticsSkipFrames(
	TEXT("r.GPUStatistics.SkipFrames"), 0,
	TEXT("Number of frame to skip before update the RHIGetGPUUsage()'s cache. (default=0)\n"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarGPUStatisticsAsync(
	TEXT("r.GPUStatistics.Async"), 1,
	TEXT("Use a separate task to update FD3DBackdoorQueryStatistics to avoid blocking the rendering thread. (enabled by default)\n"),
	ECVF_Default);

struct FGPUStatistics
{
	uint64_t LastSeenTimestamp;
	FRHIGPUUsageFractions UsageFractionsCache;
};

constexpr double NumSecondsToWait = 2.0f;
static double NumSecondsElapsed = 0;
FDelegateHandle DelayedStartHandle;
bool bAttemptedDelayedInit;

#if PLATFORM_WINDOWS || PLATFORM_LINUX
static FGpuClocker Clocker;
#endif

FCriticalSection MTQueryStatisticsCriticalSection;
TAtomic<bool> GIsASyncUpdating(false);

int32 GTicksToSkip = 0;
TStaticArray<FGPUStatistics, MAX_NUM_GPUS> GGPUStatistics;

bool QueryGlobalGPUStatistics(uint32 GPUIndex, float& OutCurrentGPUUtilization, uint64_t& OutCurrentGPUMemoryUsage, float& OutFrequencyScaling)
{
	bool Result = false;
	OutFrequencyScaling = OutCurrentGPUUtilization = OutCurrentGPUMemoryUsage = 0;
	
	if (IsRHIDeviceNVIDIA())
	{
#if PLATFORM_WINDOWS || PLATFORM_LINUX
		uint32 MaxClock;
		Result = Clocker.GetGpuMaxClock(GPUIndex, MaxClock);
		if (!Result)
		{
			return false;
		}
		
		uint32 GraphicsMHz, MemoryMHz;
		Result = Clocker.GetGpuMHz(GPUIndex, GraphicsMHz, MemoryMHz);
		if (!Result)
		{
			return false;
		}

		OutFrequencyScaling = (float)GraphicsMHz/ (float)MaxClock;

		uint32 CurrentGPUUtilization, CurrentGPUMemoryWrites;
		Result = Clocker.GetGpuUsage(GPUIndex, CurrentGPUUtilization, CurrentGPUMemoryWrites);
		if (!Result)
		{
			return false;
		}
		OutCurrentGPUUtilization = CurrentGPUUtilization/100.0f;

		uint64_t TotalMemory, FreeMemory;
		Result = Clocker.GetGpuMemoryUsage(GPUIndex, TotalMemory, FreeMemory, OutCurrentGPUMemoryUsage);

		if (!Result)
		{
			return false;
		}
#endif
	}

	return Result;
}

bool QueryCurrentProcessGPUStatistics(uint32 GPUIndex, float& OutCurrentProcessUtilization, uint64_t& OutCurrentProcessMemoryUsage, uint64_t LastSeenTimestamp, uint64_t & OutLastSeenTimestamp)
{
	bool Result = false;

	int32 PID = FPlatformProcess::GetCurrentProcessId();
	if (IsRHIDeviceNVIDIA())
	{
#if PLATFORM_WINDOWS || PLATFORM_LINUX
		uint32 CurrentProcessUtilization;
		uint32 CurrentProcessMemoryWrites;
		// The NVIDIA API sampling may not always get the latest data
		Result = Clocker.GetGpuProcessMHz(GPUIndex, FPlatformProcess::GetCurrentProcessId(), LastSeenTimestamp, CurrentProcessUtilization, CurrentProcessMemoryWrites, OutLastSeenTimestamp);
		if (!Result)
		{
			//return false;
		}
		OutCurrentProcessUtilization = CurrentProcessUtilization/100.0f;
		OutCurrentProcessMemoryUsage = CurrentProcessMemoryWrites/100.0f;

		Result = Clocker.GetGpuProcessMemoryUsage(GPUIndex, PID, OutCurrentProcessMemoryUsage);
#endif
	}
	
	return Result;
}

void UpdateGPUUsageCache()
{
	FScopeLock Lock(&MTQueryStatisticsCriticalSection);

	if (!GRHISupportsGPUUsage)
	{
		return;
	}
	
	for (uint32 GPUIndex = 0; GPUIndex < GNumExplicitGPUsForRendering; GPUIndex++)
	{
		// When doing -VMGPU, it's still sharing the same GPU but can display different usages
		// Moreover the GPU usage for each GPU when they are in fact the same ends up with statistics really odd.
		if (GVirtualMGPU && GPUIndex > 0)
		{
			GGPUStatistics[GPUIndex].UsageFractionsCache = GGPUStatistics[0].UsageFractionsCache;
			continue;
		}

		float CurrentGPUMhz, CurrentProcessMHz;
		CurrentGPUMhz = CurrentProcessMHz = 0.0f;
		uint64_t CurrentGPUMemoryUsage, CurrentProcessMemoryUsage;
		CurrentGPUMemoryUsage = CurrentProcessMemoryUsage = 0;
		float GlobalGPUFrequencyScaling = 0;
		bool Result = QueryGlobalGPUStatistics(GPUIndex, CurrentGPUMhz, CurrentGPUMemoryUsage, GlobalGPUFrequencyScaling);
		if (!Result)
		{
			UE_LOG(LogRHI, Error, TEXT("QueryStatistics failed for the entire GPU%d use"), GPUIndex);
			continue;
		}

		FRHIGPUUsageFractions NewFractions;
		NewFractions.ClockScaling = GlobalGPUFrequencyScaling;

		NewFractions.ExternalProcessesMHz = CurrentGPUMhz;
		NewFractions.ExternalProcessMemoryUsage = CurrentGPUMemoryUsage;

		if (CVarPerProcessGPUStatisticsEnable.GetValueOnAnyThread())
		{
			// Save the value here if we need to do comparison at some point
			uint64_t LastSeenTimestamp = GGPUStatistics[GPUIndex].LastSeenTimestamp;
			Result = QueryCurrentProcessGPUStatistics(GPUIndex, CurrentProcessMHz, CurrentProcessMemoryUsage, LastSeenTimestamp, GGPUStatistics[GPUIndex].LastSeenTimestamp);
			if (!Result)
			{
				// This can fail to be sampled if the process is suspended, so we just don't update the per process stats in that case
				continue;
			}
			
			// Because we have the per-process information, we can actually show what the rest of GPU is doing
			NewFractions.ExternalProcessesMHz -= CurrentProcessMHz;
			NewFractions.ExternalProcessMemoryUsage -= CurrentProcessMemoryUsage;
			NewFractions.CurrentProcessMHz = CurrentProcessMHz;
			NewFractions.CurrentProcessMemoryUsage = CurrentProcessMemoryUsage;
		}
		
		NewFractions.ExternalProcessesMHz = CurrentGPUMhz;
		NewFractions.ExternalProcessMemoryUsage = CurrentGPUMemoryUsage;
		
		GGPUStatistics[GPUIndex].UsageFractionsCache = NewFractions;
	}

	GTicksToSkip = CVarGPUStatisticsSkipFrames.GetValueOnAnyThread();
}

/** An async task used to call tick on the pending update. */
class FUpdateGPUUsageCacheTask : public FNonAbandonableTask
{
public:
	FUpdateGPUUsageCacheTask() = default;

	void DoWork()
	{
		UpdateGPUUsageCache();
		GIsASyncUpdating = false;
	}

	FORCEINLINE TStatId GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(FUpdateGPUUsageCacheTask, STATGROUP_ThreadPoolAsyncTasks);
	}
};

void InitGetGPUUsage();

void CheckForDelayedInit()
{
	if (!bAttemptedDelayedInit)
	{
		if (NumSecondsElapsed < NumSecondsToWait)
		{
			NumSecondsElapsed += FApp::GetDeltaTime();	
		}
		else
		{
			bAttemptedDelayedInit = true;
			FCoreDelegates::OnBeginFrame.Remove(DelayedStartHandle);
			InitGetGPUUsage();
		}
	}
}

void TickGPUUsageCache()
{
	check(IsInRenderingThread());
	
	if (!GRHISupportsGPUUsage)
	{
		return;
	}

	if (GTicksToSkip > 0)
	{
		GTicksToSkip--;
		return;
	}

	if (GIsASyncUpdating)
	{
		// NOP
	}
	else if (CVarGPUStatisticsAsync.GetValueOnRenderThread())
	{
		GIsASyncUpdating = true;
		(new FAutoDeleteAsyncTask<FUpdateGPUUsageCacheTask>())->StartBackgroundTask();
	}
	else
	{
		UpdateGPUUsageCache();
	}
}

FRHIGPUUsageFractions GetGPUUsage(uint32 GPUIndex)
{
	check(GRHISupportsGPUUsage);
	check(GPUIndex < GNumExplicitGPUsForRendering);
	check(IsInGameThread() || IsInRenderingThread());
	return GGPUStatistics[GPUIndex].UsageFractionsCache;
}

void InitGetGPUUsage()
{
	check(IsInGameThread());
	FlushRenderingCommands();

	check(GDynamicRHI);

	// Requires an actual RHI.
	if (GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::Null)
	{
		UE_LOG(LogRHI, Display, TEXT("FExternalGPUStatistics disabled due to null RHI."));
		return;
	}
	
	if (FApp::IsUnattended())
	{
		UE_LOG(LogRHI, Display, TEXT("FExternalGPUStatistics doesn't matter when in unattended."));
		return;
	}

	if (IsRunningCommandlet())
	{
		UE_LOG(LogRHI, Display, TEXT("FExternalGPUStatistics doesn't matter in any commandlets."));
		return;
	}

	static bool bAllowSoftwareRendering = FParse::Param(FCommandLine::Get(), TEXT("AllowSoftwareRendering"));
	if (bAllowSoftwareRendering)
	{
		UE_LOG(LogRHI, Display, TEXT("FExternalGPUStatistics is not supported with software rendering."));
		return;
	}

	ensure(GNumExplicitGPUsForRendering == 1);
	
	if (IsRHIDeviceNVIDIA())
	{
		for (uint32 GPUIndex = 0; GPUIndex < GNumExplicitGPUsForRendering; GPUIndex++)
		{
			// Nothing to do because the GpuClocker class handles the work.
		}
	}
	else if (IsRHIDeviceAMD())
	{
		for (uint32 GPUIndex = 0; GPUIndex < GNumExplicitGPUsForRendering; GPUIndex++)
		{
			// Setup AMD-SMI
		}
	}
	else if (IsRHIDeviceIntel())
	{
		for (uint32 GPUIndex = 0; GPUIndex < GNumExplicitGPUsForRendering; GPUIndex++)
		{
			//Setup IGCL
		}
	}
	else
	{
		UE_LOG(LogRHI, Error, TEXT("FExternalGPUStatistics could not be initialized on unsupported vendor!"));
		return;
	}

	FScopeLock Lock(&MTQueryStatisticsCriticalSection);
	

	// Verify both GPU statistic functions works.
	for (uint32 GPUIndex = 0; GPUIndex < GNumExplicitGPUsForRendering; GPUIndex++)
	{
		float CurrentGPUMHz, CurrentProcessMHz;
		uint64_t CurrentGPUMemoryUsage, CurrentProcessMemoryUsage;
		float GPUFrequencyScaling;
		if (!QueryGlobalGPUStatistics(GPUIndex, CurrentGPUMHz, CurrentGPUMemoryUsage, GPUFrequencyScaling))
		{
			UE_LOG(LogRHI, Error, TEXT("QueryStatistics failed for the entire GPU%d use"), GPUIndex);
			return;
		}
		if (CVarGPUStatisticsAsync.GetValueOnRenderThread())
		{
			uint64_t LasSeenTimeStamp = 0;
			if (!QueryCurrentProcessGPUStatistics(GPUIndex, CurrentProcessMHz, CurrentProcessMemoryUsage, 0, LasSeenTimeStamp))
			{
				UE_LOG(LogRHI, Error, TEXT("QueryStatistics failed for the current process use of GPU%d"), GPUIndex);
				return;
			}	
		}
	}

	RHIGetGPUUsage = &GetGPUUsage;
	GRHISupportsGPUUsage = true;
	UE_LOG(LogRHI, Display, TEXT("ExternalGPUStatistics module fully operational"));
} // InitGetGPUUsage()

void ShutdownGetGPUUsage()
{
	check(IsInGameThread());
	if (!GRHISupportsGPUUsage)
	{
		return;
	}

	FlushRenderingCommands();

	FScopeLock Lock(&MTQueryStatisticsCriticalSection);
	
	GRHISupportsGPUUsage = false;
	RHIGetGPUUsage = nullptr;
	UE_LOG(LogRHI, Display, TEXT("ExternalGPUStatistics module is no longer operational"));
}

void OnChangeGPUStatisticsEnable(IConsoleVariable* CVar)
{
	check(IsInGameThread());
	bool bDesireEnabled = CVar->GetInt() != 0;

	if (bDesireEnabled != GRHISupportsGPUUsage)
	{
		if (bDesireEnabled)
		{
			InitGetGPUUsage();
		}
		else
		{
			ShutdownGetGPUUsage();
		}
	}
}

void InitExternalGPUStatisticsModule()
{
	if (CVarGPUStatisticsEnable.GetValueOnGameThread() != 0)
	{
		// Need to delay this by a couple seconds because the API can take a bit to populate
		bAttemptedDelayedInit = false;
	}
	else
	{
		UE_LOG(LogRHI, Display, TEXT("FExternalGPUStatistics has been disabled with r.GPUStatistics=0"));
	}

	DelayedStartHandle = FCoreDelegates::OnBeginFrame.AddStatic(CheckForDelayedInit);
	FCoreDelegates::OnBeginFrameRT.AddStatic(TickGPUUsageCache);
	CVarGPUStatisticsEnable.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateStatic(&OnChangeGPUStatisticsEnable));
}

} // namespace

class FExternalGPUStatistics : public IExternalGPUStatistics
{
	/** IModuleInterface implementation */
#if WITH_EDITOR
	virtual void StartupModule() override
	{
		InitExternalGPUStatisticsModule();
	}

	virtual void ShutdownModule() override
	{
		
	}
#endif
};

IMPLEMENT_MODULE( FExternalGPUStatistics, ExternalGPUStatistics )

// Works around a bug where the module is compiled and linked into staged build, but not initializing because not in the .upluginmanifest
#if !WITH_EDITOR
class FExternalGPUStatisticsModuleInit
{
public:
	FExternalGPUStatisticsModuleInit()
	{
		FCoreDelegates::OnPostEngineInit.AddStatic(&InitExternalGPUStatisticsModule);
	}
};

FExternalGPUStatisticsModuleInit GExternalGPUStatisticsModuleInit;
#endif
