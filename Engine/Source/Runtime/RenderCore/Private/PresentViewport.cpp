// Copyright Epic Games, Inc. All Rights Reserved.

#include "PresentViewport.h"

#include "Features/IModularFeatures.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreStats.h"
#include "Misc/ScopeLock.h"
#include "Performance/LatencyMarkerModule.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderCore.h"
#include "RenderTimer.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "Stats/ThreadIdleStats.h"
#include "Templates/Function.h"

DECLARE_CYCLE_STAT(TEXT("Total Render Thread time including dependent waits"), STAT_RenderThreadCriticalPath, STATGROUP_Threading);
CSV_DEFINE_CATEGORY(RenderThreadIdle, true);

// RT stat including waits toggle. Off by default for historical tracking reasons
static TAutoConsoleVariable<int32> CVarRenderThreadTimeIncludesDependentWaits(
	TEXT("r.RenderThreadTimeIncludesDependentWaits"),
	0,
	TEXT("0: RT stat only includes non-idle time, 1: RT stat includes dependent waits (matching RenderThreadTime_CriticalPath)"),
	ECVF_Default
);

namespace UE::RenderCore::Private
{
	/**
	 * Maintains a local copy of ILatencyMarkerModule modules to prevent stalling the RHI thread.
	 *
	 * The RHI thread accesses this list every frame, and keeping a local copy of this list avoids needing to acquire
	 * the global modular features lock. That lock is held while broadcasting registration to all
	 * OnModularFeatureRegistered listeners, so any long-running callback can cause the lock to be held for a long
	 * time. During loading screens, where rendering is decoupled from the game thread, this can cause hitches.
	 */
	class FLatencyMarkerModuleList
	{
	public:
		static FLatencyMarkerModuleList& Get()
		{
			static FLatencyMarkerModuleList Instance;
			return Instance;
		}

		void ForEachModule(TFunctionRef<void(ILatencyMarkerModule&)> Function)
		{
			UE::TScopeLock Lock(ModulesCriticalSection);
			for (ILatencyMarkerModule* Module : Modules)
			{
				Function(*Module);
			}
		}

	private:
		FLatencyMarkerModuleList()
		{
			IModularFeatures& ModularFeatures = IModularFeatures::Get();

			IModularFeatures::FScopedLockModularFeatureList ModularFeatureListLock;

			Modules = ModularFeatures.GetModularFeatureImplementations<ILatencyMarkerModule>(ILatencyMarkerModule::GetModularFeatureName());
			RegisteredHandle = ModularFeatures.OnModularFeatureRegistered().AddRaw(this, &FLatencyMarkerModuleList::HandleModularFeatureRegistered);
			UnregisteredHandle = ModularFeatures.OnModularFeatureUnregistered().AddRaw(this, &FLatencyMarkerModuleList::HandleModularFeatureUnregistered);
		}

		~FLatencyMarkerModuleList()
		{
			IModularFeatures& ModularFeatures = IModularFeatures::Get();

			ModularFeatures.OnModularFeatureRegistered().Remove(RegisteredHandle);
			ModularFeatures.OnModularFeatureUnregistered().Remove(UnregisteredHandle);
		}

		void HandleModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature)
		{
			if (Type == ILatencyMarkerModule::GetModularFeatureName())
			{
				UE::TScopeLock Lock(ModulesCriticalSection);
				Modules.AddUnique(static_cast<ILatencyMarkerModule*>(ModularFeature));
			}
		}

		void HandleModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature)
		{
			if (Type == ILatencyMarkerModule::GetModularFeatureName())
			{
				UE::TScopeLock Lock(ModulesCriticalSection);
				Modules.Remove(static_cast<ILatencyMarkerModule*>(ModularFeature));
			}
		}

		FCriticalSection ModulesCriticalSection;
		TArray<ILatencyMarkerModule*> Modules;
		FDelegateHandle RegisteredHandle;
		FDelegateHandle UnregisteredHandle;
	};

	void InitLatencyMarkerModuleList()
	{
		FLatencyMarkerModuleList::Get();
	}
}

void UE::RenderCore::SetPresentLatencyMarkerStart(uint64 FrameNumber)
{
	using namespace UE::RenderCore::Private;

	FLatencyMarkerModuleList& ModuleList = FLatencyMarkerModuleList::Get();
	ModuleList.ForEachModule([FrameNumber](ILatencyMarkerModule& LatencyMarkerModule)
	{
		LatencyMarkerModule.SetPresentLatencyMarkerStart(FrameNumber);
	});
}

void UE::RenderCore::SetPresentLatencyMarkerEnd(uint64 FrameNumber)
{
	using namespace UE::RenderCore::Private;

	FLatencyMarkerModuleList& ModuleList = FLatencyMarkerModuleList::Get();
	ModuleList.ForEachModule([FrameNumber](ILatencyMarkerModule& LatencyMarkerModule)
	{
		LatencyMarkerModule.SetPresentLatencyMarkerEnd(FrameNumber);
	});
}

void UE::RenderCore::SetRenderSubmitLatencyMarkerStart(uint64 FrameNumber)
{
	using namespace UE::RenderCore::Private;

	FLatencyMarkerModuleList& ModuleList = FLatencyMarkerModuleList::Get();
	ModuleList.ForEachModule([FrameNumber](ILatencyMarkerModule& LatencyMarkerModule)
	{
		LatencyMarkerModule.SetRenderSubmitLatencyMarkerStart(FrameNumber);
	});
}

void UE::RenderCore::SetRenderSubmitLatencyMarkerEnd(uint64 FrameNumber)
{
	using namespace UE::RenderCore::Private;

	FLatencyMarkerModuleList& ModuleList = FLatencyMarkerModuleList::Get();
	ModuleList.ForEachModule([FrameNumber](ILatencyMarkerModule& LatencyMarkerModule)
	{
		LatencyMarkerModule.SetRenderSubmitLatencyMarkerEnd(FrameNumber);
	});
}

void UE::RenderCore::PresentViewport_RenderThread(FRHICommandListImmediate& RHICmdList, const FPresentViewportRequest& Request)
{
	FRHIViewport* Viewport = Request.Viewport;
	FRHITexture* BackBuffer = Request.BackBuffer;

	check(IsInRenderingThread());

	uint32 StartTime = FPlatformTime::Cycles();

	if (GRHIGlobals.NeedsExtraTransitions)
	{
		TArray<FRHITransitionInfo, TInlineAllocator<2>> Transitions =
		{
			FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::Present)
		};

		if (Viewport)
		{
			if (FRHITexture* OptionalSDRBuffer = Viewport->GetOptionalSDRBackBuffer(BackBuffer))
			{
				RHICmdList.Transition(FRHITransitionInfo(OptionalSDRBuffer, ERHIAccess::Unknown, ERHIAccess::Present));
			}
		}

		RHICmdList.Transition(Transitions);
	}

	if (Viewport)
	{
		RHICmdList.EnqueueLambda([CurrentFrameCounter = GFrameCounterRenderThread, Viewport](FRHICommandListImmediate& InRHICmdList)
		{
			Viewport->SetPresentLatencyCallbacks(
				[CurrentFrameCounter]() { SetPresentLatencyMarkerStart(CurrentFrameCounter); },
				[CurrentFrameCounter]() { SetPresentLatencyMarkerEnd(CurrentFrameCounter); }
			);
		});

		RHICmdList.EndDrawingViewport(Viewport, FRHIPresentArgs(/*.bPresent*/ Request.bPresent, /*.bLockToVsync*/ Request.bLockToVsync));
	}

	uint32 EndTime = FPlatformTime::Cycles();

	GSwapBufferTime = EndTime - StartTime;
	SET_CYCLE_COUNTER(STAT_PresentTime, GSwapBufferTime);

	static uint32 LastTimestamp = FPlatformTime::Cycles();
	uint32 ThreadTime = EndTime - LastTimestamp;
	LastTimestamp = EndTime;

	uint32 RenderThreadIdle = 0;

	UE::Stats::FThreadIdleStats& RenderThread = UE::Stats::FThreadIdleStats::Get();
	GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForAllOtherSleep] = RenderThread.Waits;
	GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForGPUPresent] += GSwapBufferTime;

	SET_CYCLE_COUNTER(STAT_RenderingIdleTime_RenderThreadSleepTime, GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForAllOtherSleep]);
	SET_CYCLE_COUNTER(STAT_RenderingIdleTime_WaitingForGPUQuery   , GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForGPUQuery     ]);
	SET_CYCLE_COUNTER(STAT_RenderingIdleTime_WaitingForGPUPresent , GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForGPUPresent   ]);

	const uint32 RenderThreadNonCriticalWaits = RenderThread.Waits - RenderThread.WaitsCriticalPath;
	const uint32 RenderThreadWaitingForGPUQuery = GRenderThreadIdle[ERenderThreadIdleTypes::WaitingForGPUQuery];

	// Set the RenderThreadIdle CSV stats
	CSV_CUSTOM_STAT(RenderThreadIdle, Total          , FPlatformTime::ToMilliseconds(RenderThread.Waits            ), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(RenderThreadIdle, CriticalPath   , FPlatformTime::ToMilliseconds(RenderThread.WaitsCriticalPath), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(RenderThreadIdle, SwapBuffer     , FPlatformTime::ToMilliseconds(GSwapBufferTime               ), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(RenderThreadIdle, NonCriticalPath, FPlatformTime::ToMilliseconds(RenderThreadNonCriticalWaits  ), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(RenderThreadIdle, GPUQuery       , FPlatformTime::ToMilliseconds(RenderThreadWaitingForGPUQuery), ECsvCustomStatOp::Set);

	for (int32 Index = 0; Index < ERenderThreadIdleTypes::Num; Index++)
	{
		RenderThreadIdle += GRenderThreadIdle[Index];
		GRenderThreadIdle[Index] = 0;
	}

	SET_CYCLE_COUNTER(STAT_RenderingIdleTime, RenderThreadIdle);
	GRenderThreadTime = (ThreadTime > RenderThreadIdle) ? (ThreadTime - RenderThreadIdle) : ThreadTime;
	GRenderThreadWaitTime = RenderThreadIdle;

	// Compute GRenderThreadTimeCriticalPath
	uint32 RenderThreadNonCriticalPathIdle = RenderThreadIdle - RenderThread.WaitsCriticalPath;
	GRenderThreadTimeCriticalPath = (ThreadTime > RenderThreadNonCriticalPathIdle) ? (ThreadTime - RenderThreadNonCriticalPathIdle) : ThreadTime;
	SET_CYCLE_COUNTER(STAT_RenderThreadCriticalPath, GRenderThreadTimeCriticalPath);

	if (CVarRenderThreadTimeIncludesDependentWaits.GetValueOnRenderThread())
	{
		// Optionally force the renderthread stat to include dependent waits
		GRenderThreadTime = GRenderThreadTimeCriticalPath;
	}

	// Reset the idle stats
	RenderThread.Reset();

	static TOptional<uint32> RHITCycles;
	if (IsRunningRHIInSeparateThread())
	{
		RHICmdList.EnqueueLambda([](FRHICommandListImmediate&)
		{
			// Update RHI thread time
			UE::Stats::FThreadIdleStats& RHIThreadStats = UE::Stats::FThreadIdleStats::Get();

			if (!RHITCycles.IsSet())
			{
				RHITCycles = FPlatformTime::Cycles();
			}

			uint32 Next = FPlatformTime::Cycles();

			int32 Result = int32(Next - RHITCycles.GetValue() - RHIThreadStats.Waits);
			RHITCycles = Next;

			FPlatformAtomics::AtomicStore((int32*)&GRHIThreadTime, FMath::Max(Result, 0));
			RHIThreadStats.Reset();
		});
	}
	else
	{
		RHITCycles.Reset();
	}
}
