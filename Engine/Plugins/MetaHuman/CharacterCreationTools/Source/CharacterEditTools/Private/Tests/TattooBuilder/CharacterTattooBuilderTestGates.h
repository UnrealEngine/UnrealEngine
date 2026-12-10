// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "TattooBuilder/CharacterTattooBuilderPasses.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"

/**
 * Test gates and platform-independent GPU measurement helpers. CPU-vs-GPU parity tests never pass without verifying: a missing GPU path is a skip only on the documented
 * unsupported list, and a failure on every other RHI. Wall-clock budgets warn unless -TattooPerfGate. Header-only; include
 * from test .cpp files of this module.
 */
namespace UE::CharacterEditTools::Tattoo::Tests
{
	/**
	 * True when the tattoo GPU passes must be available: a real (non-null) RHI that renders at SM5 or above with typed UAV loads of the
	 * accumulation formats. The documented unsupported list, where a missing GPU path is a skip: the null RHI, no rendering (-nullrhi,
	 * commandlets), feature level below SM5 (mobile previews), no typed UAV loads of PF_FloatRGBA / PF_R16F.
	 */
	inline bool IsTattooGPURequired()
	{
		using namespace UE::CharacterEditTools::Shaders;
		return GIsRHIInitialized && GDynamicRHI && !GUsingNullRHI && FApp::CanEverRender() && IsFeatureLevelSupported(GMaxRHIShaderPlatform, ERHIFeatureLevel::SM5)
			&& RHIIsTypedUAVLoadSupported(TattooAccumFormat) && RHIIsTypedUAVLoadSupported(TattooMaxFormat);
	}

	/**
	 * Call when the GPU path InWhat needs is unavailable; returns the test result. On an unsupported platform: a warning ("NOT verified") and
	 * true (a visible skip). On a real RHI that must have the tattoo shaders: AddError and false (the test fails).
	 */
	inline bool SkipOrFailWithoutTattooGPU(FAutomationTestBase& InTest, const TCHAR* InWhat)
	{
		if (IsTattooGPURequired())
		{
			InTest.AddError(FString::Printf(TEXT("The tattoo GPU shaders are missing on a real RHI (%s, SM5+): %s cannot be verified."), GDynamicRHI->GetName(), InWhat));
			return false;
		}
		InTest.AddWarning(FString::Printf(TEXT("Skipped: unsupported platform for the tattoo GPU passes (null RHI, no rendering, below SM5 or no typed UAV loads); %s is NOT verified."), InWhat));
		return true;
	}

	/** -TattooPerfGate: wall-clock budgets fail the test (dedicated perf runs); without it they only warn. */
	inline bool IsTattooPerfGateOn()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("TattooPerfGate"));
	}

	/**
	 * A wall-clock budget. Shared or virtualised CI GPUs make timings noisy, so in the normal EngineFilter pass an overrun is a
	 * warning; -TattooPerfGate makes it an error. The measurement itself (CSV, AddInfo) stays with the caller.
	 */
	inline void CheckTattooPerfBudget(FAutomationTestBase& InTest, const FString& InWhat, bool bInWithinBudget)
	{
		if (bInWithinBudget)
		{
			InTest.AddInfo(FString::Printf(TEXT("Within budget: %s"), *InWhat));
		}
		else if (IsTattooPerfGateOn())
		{
			InTest.AddError(FString::Printf(TEXT("Over budget (-TattooPerfGate): %s"), *InWhat));
		}
		else
		{
			InTest.AddWarning(FString::Printf(TEXT("Over budget (wall clock, warn-only without -TattooPerfGate): %s"), *InWhat));
		}
	}

	/** GPU and process memory at one point (render thread flushed first). Every value comes from the RHI or FPlatformMemory, so it works on any platform. */
	struct FMemorySample
	{
		/** RHIGetMemoryStats().UsedLocal (on Vulkan refreshed once per frame, so mostly constant inside a single-frame test). */
		uint64 GpuUsedLocal = 0;
		/** RHIGetTextureMemoryStats() streaming + non-streaming texture bytes (live textures and render targets). */
		uint64 GpuTextures = 0;
		/** GRenderTargetPool (pooled render targets, KB): whole pool and the part in use. */
		uint32 PoolKB = 0;
		uint32 PoolUsedKB = 0;
		/** Process memory. */
		uint64 CpuUsedPhysical = 0;
		uint64 CpuPeakUsedPhysical = 0;

		static FMemorySample Take()
		{
			FlushRenderingCommands();
			FMemorySample Sample;
			ENQUEUE_RENDER_COMMAND(TattooMemorySample)([&Sample](FRHICommandListImmediate&)
			{
				if (GDynamicRHI)
				{
					FRHIMemoryStats Stats;
					RHIGetMemoryStats(Stats);
					Sample.GpuUsedLocal = Stats.UsedLocal;
					FTextureMemoryStats TextureStats;
					RHIGetTextureMemoryStats(TextureStats);
					Sample.GpuTextures = TextureStats.StreamingMemorySize + TextureStats.NonStreamingMemorySize;
				}
				uint32 Count = 0;
				GRenderTargetPool.GetStats(Count, Sample.PoolKB, Sample.PoolUsedKB);
			});
			FlushRenderingCommands();
			const FPlatformMemoryStats Cpu = FPlatformMemory::GetStats();
			Sample.CpuUsedPhysical = Cpu.UsedPhysical;
			Sample.CpuPeakUsedPhysical = Cpu.PeakUsedPhysical;
			return Sample;
		}
	};

	/**
	 * Scoped: GPU timestamps are written once the preceding work has finished, so a stage's end mark covers the stage's work. Only
	 * the Vulkan RHI exposes the choice (r.Vulkan.TimestampQueryStage, set to bottom of pipe here and restored afterwards); on every
	 * other RHI this is a no-op. Benchmarks use this instead of touching RHI-specific console variables themselves.
	 */
	class FScopedEndOfPipeGpuTimestamps
	{
	public:
		FScopedEndOfPipeGpuTimestamps()
			: TimestampStage(IConsoleManager::Get().FindConsoleVariable(TEXT("r.Vulkan.TimestampQueryStage")))
		{
			if (TimestampStage)
			{
				PreviousTimestampStage = TimestampStage->GetInt();
				PreviousSetByFlags = TimestampStage->GetFlags() & ECVF_SetByMask;
				TimestampStage->SetWithCurrentPriority(1, NAME_None, /*MaxPriority*/ ECVF_SetByConsole, /*MinPriority*/ ECVF_SetByCode);
			}
		}

		~FScopedEndOfPipeGpuTimestamps()
		{
			if (TimestampStage)
			{
				TimestampStage->ClearFlags(ECVF_SetByMask);
				TimestampStage->Set(PreviousTimestampStage, static_cast<EConsoleVariableFlags>(PreviousSetByFlags));
			}
		}

		UE_NONCOPYABLE(FScopedEndOfPipeGpuTimestamps);

	private:
		IConsoleVariable* TimestampStage = nullptr;
		int32 PreviousTimestampStage = 0;
		uint32 PreviousSetByFlags = 0;
	};

	/** One info line naming the GPU, the RHI and whether RDG uses a transient allocator (benchmark context, any RHI). */
	inline void AddGpuEnvironmentInfo(FAutomationTestBase& InTest)
	{
		const IConsoleVariable* TransientAllocator = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.TransientAllocator"));
		InTest.AddInfo(FString::Printf(TEXT("GPU %s, RHI %s, r.RDG.TransientAllocator = %s"), *GRHIAdapterName, GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"),
			TransientAllocator ? *TransientAllocator->GetString() : TEXT("(none)")));
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
