// Copyright Epic Games, Inc. All Rights Reserved.

#include "DebugDrawLabelPool.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "DebugDraw.h"
#include "DebugDrawCVarNames.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Tuple.h"
#include "VisualLogger/VisualLogger.h"

#include <atomic>

namespace UE::DebugDraw
{

/**
 * One pending label entry in FLabelPool.
 * Description is captured inline (no FString, no heap) so the sink hot path is allocation-free.
 * Strings longer than InlineDescriptionMax-1 are truncated.
 */
struct FLabelEntry
{
	FColor Color = FColor::White;
	int32 DescriptionLen = 0;
	// Per-entry footprint ~520 B (4 FColor + 4 DescriptionLen + 256 * 2 Description; TCHAR is 2 B on all UE platforms).
	// The world position lives in FLabelPool::Positions, parallel to Storage, so the cull loop strides 24 B contiguous positions instead of these string-dominated entries.
	static constexpr int32 InlineDescriptionMax = 256;
	TCHAR Description[InlineDescriptionMax] = {};
};

/**
 * Lock-free label pool. Mirrors the producer / drain shape of UE::DebugDraw::FLinePool: lock-free Add on the hot path, GT-side cull + drain at frame end.
 *
 * Per-frame lifecycle:
 *
 * Add() (sink hot path, any thread):
 *   - Reserves a slot via atomic fetch_add and memcpys the description inline.
 *
 * EndFrameSnapshot() (game thread):
 *   - Cull pipeline: distance sanity guard, frustum cull, top-N keep-nearest.
 *
 * DrainViaShaderText() (game thread):
 *   - Emits each survivor via UE::DebugDraw::Text.
 *
 * AutoGrowIfNeeded() (game thread, after Drain - Staging indices into Storage must complete first):
 *   - Resizes Storage to fit demand up to MaxPoolSize.
 */
class FLabelPool
{
public:
	void Init(int32 MaxLabels);
	void Reset();
	void Add(const FVector& WorldLocation, const FColor& Color, FStringView Description, EFrustumCullPolicy FrustumCullPolicy);
	void EndFrameSnapshot(const FFrameContext& FrameContext, int32 MaxLabelsKept, bool& bOutOverflowed);
	void DrainViaShaderText(float ScreenSizePx);
	int32 AutoGrowIfNeeded(int32 ObservedDemand);

	int32 GetLastFrameDemand() const { return LastFrameDemand; }
	int32 GetLastFrameKept() const { return LastFrameKept; }
	int32 GetCapacity() const { return Storage.Num(); }

private:
	TArray<FLabelEntry> Storage;
	// Hot cull fields, parallel to Storage: the distance + frustum loop only touches Positions and PreCulledFlags.
	TArray<FVector> Positions;
	TArray<uint8> PreCulledFlags;
	// Cache-line aligned; bOverflowed shares the line (false sharing only on overflow, rare in practice).
	alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
	std::atomic<int32> bOverflowed{ 0 };
	// (DistSq, StorageIndex) pairs: sort moves 16 B records instead of full ~520 B FLabelEntry copies.
	TArray<TPair<double, int32>> Staging;
	// Persistent top-N scratch for EndFrameSnapshot; a local would heap-allocate every frame once MaxLabelsKept exceeds any inline capacity.
	TArray<TPair<double, int32>> KeptScratch;
	int32 LastFrameDemand = 0;
	int32 LastFrameKept = 0;
};

namespace Private
{
	// Shared default for the CVar registration and the runtime-module fallback.
	constexpr int32 GDefaultMaxLabelSlots = 8192;

	// Per-frame slot reservation cap. Initial value comes from this CVar at module init; auto-grows on overflow up to MaxPoolSize.
	int32 GMaxLabelSlots = GDefaultMaxLabelSlots;
	FAutoConsoleVariableRef CVarMaxLabelSlots(
		UE::DebugDraw::CVarNames::LabelMaxSlots,
		GMaxLabelSlots,
		TEXT("Per-frame slot reservation cap for the DebugDraw label pool.\n")
		TEXT("Bounds the worst-case allocation; the actual rendered count is separately capped by UE.DebugDraw.Label.MaxPerFrame after culling.\n")
		TEXT("Auto-grows on overflow up to the [64, 256K] clamp; the resize lands at the frame's publish point, before the next frame's submissions."),
		ECVF_Default);

	int32 GLogStats = 0;
	FAutoConsoleVariableRef CVarLogStats(
		UE::DebugDraw::CVarNames::LabelLogStats,
		GLogStats,
		TEXT("If non-zero, log peak per-frame label demand + kept count + overflow status on each EndFrameSnapshot.\n")
		TEXT("Use to size UE.DebugDraw.Label.MaxSlots / UE.DebugDraw.Label.MaxPerFrame from real workloads."),
		ECVF_Default);

	// Top-N keep-nearest cap applied at EndFrameSnapshot. Distinct from UE.DebugDraw.Label.MaxSlots (per-frame reservation cap).
	int32 GMaxLabelsPerFrame = 256;
	FAutoConsoleVariableRef CVarMaxLabelsPerFrame(
		UE::DebugDraw::CVarNames::LabelMaxPerFrame,
		GMaxLabelsPerFrame,
		TEXT("Max number of debug-draw labels kept after the top-N keep-nearest cull; 0 disables (keep all)."),
		ECVF_Default);

	// Soft minimum so UE.DebugDraw.Label.MaxSlots=0 does not disable labels entirely.
	constexpr int32 MinPoolSize = 64;

	// Upper bound on auto-grow. Worst-case residency at full clamp ~ 136 MB (256K * ~545 B per slot across Storage + Positions + PreCulledFlags; TCHAR is 2 B on all UE platforms).
	constexpr int32 MaxPoolSize = 256 * 1024;

	FLabelPool GLabelPool;

	// Primary switch consulted at UE::DebugDraw::DrainLabelPool_GT (a free function, not a FLabelPool member).
	// VLog replay (FVisualLogEntryRenderer::EmitLabel + AVisualLoggerRenderingActorBase::GetDebugShapes) also early-outs on this flag.
	int32 GLabelsEnabled = 1;
	FAutoConsoleVariableRef CVarLabelsEnabled(
		UE::DebugDraw::CVarNames::LabelEnabled,
		GLabelsEnabled,
		TEXT("Primary switch for debug shape labels.\n")
		TEXT("  0 = drop every DebugDraw label at the drain and skip the cull/emit work\n")
		TEXT("      (submission still pays its slot reservation, and the drain's early-out still resets the pool).\n")
		TEXT("  1 = emit labels (default)."),
		ECVF_Default);
} // namespace Private

void EnqueueLabel(const FVector& WorldLocation, const FColor& Color, const FStringView Description, const EFrustumCullPolicy FrustumCullPolicy)
{
	Private::GLabelPool.Add(WorldLocation, Color, Description, FrustumCullPolicy);
}

void FLabelPool::Init(const int32 MaxLabels)
{
	const int32 Clamped = FMath::Max(MaxLabels, Private::MinPoolSize);
	// Zero-init so an AutoRTFM rollback on a never-yet-written slot restores deterministic zeros (DescriptionLen=0 -> Drain reads an empty FStringView) instead of uninitialized memory.
	Storage.SetNumZeroed(Clamped);
	Positions.SetNumZeroed(Clamped);
	PreCulledFlags.SetNumZeroed(Clamped);

	WriteCursor.store(0, std::memory_order_relaxed);
	bOverflowed.store(0, std::memory_order_relaxed);
	Staging.Reset();
	LastFrameDemand = 0;
}

void FLabelPool::Reset()
{
	WriteCursor.store(0, std::memory_order_relaxed);
	bOverflowed.store(0, std::memory_order_relaxed);
	Staging.Reset();
	LastFrameDemand = 0;
	LastFrameKept = 0;

	if (PreCulledFlags.Num() > 0)
	{
		FMemory::Memzero(PreCulledFlags.GetData(), PreCulledFlags.Num() * sizeof(uint8));
	}
}

int32 FLabelPool::AutoGrowIfNeeded(const int32 ObservedDemand)
{
	// Single-writer contract: must run on the game thread after DrainViaShaderText so no Add() worker is in flight when Storage / PreCulledFlags realloc.
	check(IsInGameThread());

	const int32 CurrentCap = Storage.Num();
	if (ObservedDemand <= CurrentCap)
	{
		return 0;
	}
	const int32 NewCap = FMath::Clamp(ObservedDemand, CurrentCap, Private::MaxPoolSize);
	if (NewCap == CurrentCap)
	{
		return 0;
	}
	Storage.SetNumZeroed(NewCap);
	Positions.SetNumZeroed(NewCap);
	PreCulledFlags.SetNumZeroed(NewCap);

	Private::GMaxLabelSlots = NewCap;
	return NewCap;
}

void FLabelPool::Add(const FVector& WorldLocation, const FColor& Color, const FStringView Description, const EFrustumCullPolicy FrustumCullPolicy)
{
	// No CPU-profiler scope here: this is the any-thread hot path and the per-call scope cost rivals the memcpy of real work.
	// The batched EndFrameSnapshot / DrainViaShaderText scopes cover the pool in captures.

	// Mirrors UE::DebugDraw::ReserveLineSlots' AutoRTFM pattern: the slot reservation is not rolled back on abort.
	const int32 Slot = AutoRTFM::Open([this]() -> int32
	{
		const int32 BaseSlot = WriteCursor.fetch_add(1, std::memory_order_relaxed);
		const int64 EndSlot = static_cast<int64>(BaseSlot) + 1;
		if (BaseSlot < 0 || EndSlot > Storage.Num())
		{
			bOverflowed.store(1, std::memory_order_relaxed);
			return INDEX_NONE;
		}
		return BaseSlot;
	});

	if (Slot == INDEX_NONE)
	{
		return;
	}

	PreCulledFlags[Slot] = (FrustumCullPolicy == EFrustumCullPolicy::Skip) ? 1 : 0;
	Positions[Slot] = WorldLocation;

	FLabelEntry& Entry = Storage[Slot];
	Entry.Color = Color;

	const int32 Copy = FMath::Min(Description.Len(), FLabelEntry::InlineDescriptionMax - 1);
	if (Copy > 0)
	{
		FMemory::Memcpy(Entry.Description, Description.GetData(), Copy * sizeof(TCHAR));
	}
	Entry.Description[Copy] = TEXT('\0');
	Entry.DescriptionLen = Copy;
}

// MaxLabelsKept <= 0 disables the top-N cap; FrameContext.TextMaxDistance <= 0 disables the distance guard.
void FLabelPool::EndFrameSnapshot(const FFrameContext& FrameContext, const int32 MaxLabelsKept, bool& bOutOverflowed)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_LabelPool_EndFrameSnapshot);

	checkSlow(Staging.IsEmpty());

	const int32 Claimed = WriteCursor.load(std::memory_order_relaxed);
	const int32 Count = FMath::Min(Claimed, Storage.Num());
	bOutOverflowed = bOverflowed.exchange(0, std::memory_order_relaxed) != 0;
	LastFrameDemand = Claimed;

	Staging.Reset();
	if (Count <= 0)
	{
		LastFrameKept = 0;
		WriteCursor.store(0, std::memory_order_relaxed);
		return;
	}

	const FVector CameraLocation(FrameContext.ViewOrigin);
	const double MaxDistanceSq = FrameContext.TextMaxDistance > 0.0f
		? static_cast<double>(FrameContext.TextMaxDistance) * static_cast<double>(FrameContext.TextMaxDistance)
		: 0.0;

	Staging.Reserve(Count);
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		const FVector& Position = Positions[Idx];
		// Primary-view distance orders the top-N keep-nearest; the guard uses the nearest published view so a label close to any viewport survives.
		const double DistSq = FVector::DistSquared(Position, CameraLocation);
		if (MaxDistanceSq > 0.0 && FrameContext.MinDistSquaredToViews(Position) > MaxDistanceSq)
		{
			continue;
		}
		if (PreCulledFlags[Idx] == 0 && !FrameContext.IsInFrustum(Position))
		{
			continue;
		}
		Staging.Emplace(DistSq, Idx);
	}

	auto LessByDistSq = [](const TPair<double, int32>& A, const TPair<double, int32>& B)
	{
		return A.Key < B.Key;
	};
	const bool bCapBinds = MaxLabelsKept > 0 && Staging.Num() > MaxLabelsKept;
	if (bCapBinds)
	{
		Staging.Heapify(LessByDistSq);

		KeptScratch.Reset();
		KeptScratch.Reserve(MaxLabelsKept);
		for (int32 Idx = 0; Idx < MaxLabelsKept; ++Idx)
		{
			TPair<double, int32> Top;
			Staging.HeapPop(Top, LessByDistSq, EAllowShrinking::No);
			KeptScratch.Add(MoveTemp(Top));
		}

		// Swap instead of copy-back: both arrays are persistent members, so capacities stabilize after the first capped frame.
		Swap(Staging, KeptScratch);
	}
	else
	{
		Staging.Sort(LessByDistSq);
	}

	LastFrameKept = Staging.Num();
}

void FLabelPool::DrainViaShaderText(const float ScreenSizePx)
{
	auto ResetCursorAndFlags = [this]()
	{
		const int32 Claimed = WriteCursor.load(std::memory_order_relaxed);
		const int32 CountToClear = FMath::Min(Claimed, PreCulledFlags.Num());
		if (CountToClear > 0)
		{
			FMemory::Memzero(PreCulledFlags.GetData(), CountToClear * sizeof(uint8));
		}
		WriteCursor.store(0, std::memory_order_relaxed);
	};

	if (Staging.IsEmpty())
	{
		ResetCursorAndFlags();
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_LabelPool_DrainViaShaderText);

	// AlwaysOnTop so labels render as a 2D overlay above any WorldDepth-tier debug shape.
	// Reverse iteration emits farthest-first; the AOT pass has no depth test so the nearest label (drawn last) wins overlapping pixels.
	for (int32 Idx = Staging.Num() - 1; Idx >= 0; --Idx)
	{
		const TPair<double, int32>& Pair = Staging[Idx];
		const FLabelEntry& Entry = Storage[Pair.Value];
		const FStringView DescView(Entry.Description, Entry.DescriptionLen);
		const EFrustumCullPolicy EntryCullPolicy = (PreCulledFlags[Pair.Value] != 0)
			? EFrustumCullPolicy::Skip
			: EFrustumCullPolicy::Apply;
		// Fully qualified to disambiguate from any 'Text' symbol the unity build may pull into scope.
		UE::DebugDraw::Text(Positions[Pair.Value], DescView, Entry.Color, ScreenSizePx, EDepthTest::AlwaysOnTop, FVector2f::ZeroVector, FColor::Black, EntryCullPolicy);
	}

	Staging.Reset();
	ResetCursorAndFlags();
}

/**
 * Module entry points consumed by FDebugDrawModule.
 *
 * InitLabelPool: read MaxSlots CVar, size Storage.
 * ShutdownLabelPool: reset pool state via FLabelPool::Reset(). Storage is not freed; it lives with the process-global GLabelPool until static destruction.
 *                    FDebugDrawModule::ShutdownModule severs both DRAIN paths before calling this - it removes the OnEndFrame delegate and destroys the view extension (whose
 *                    BeginRenderViewFamily reaches the drain via PublishFrameIfNeeded) - so no concurrent drain or pool resize can run against the pool while it is torn down.
 *                    That says nothing about writers: Add() is reached from UE::DebugDraw::EnqueueLabel, a public
 *                    submission entry point independent of both delegates, so submission safety at teardown rests on
 *                    the caller contract in DebugDraw.h, not on these delegates.
 * DrainLabelPool_GT: full per-frame drain; called from PublishFrame (which PublishFrameIfNeeded gates) BEFORE the text-pool
 *                    snapshot so the labels submitted here land in the same frame's UE::DebugDraw::Text output.
 */
void InitLabelPool()
{
	Private::GLabelPool.Init(Private::GMaxLabelSlots);
}

void ShutdownLabelPool()
{
	Private::GLabelPool.Reset();
}

void DrainLabelPool_GT()
{
	using namespace Private;

	FLabelPool& Pool = GLabelPool;

	if (GLabelsEnabled == 0)
	{
		Pool.Reset();
		return;
	}

	const FFrameContext FrameContext = CaptureFrameContext();
	const int32 MaxLabelsKept = FMath::Max(0, GMaxLabelsPerFrame);

	bool bOverflowed = false;
	Pool.EndFrameSnapshot(FrameContext, MaxLabelsKept, bOverflowed);

	Pool.DrainViaShaderText(static_cast<float>(FrameContext.TextFontSize));

	// At-clamp transition flag: log only on first overflow until recovery so the per-frame drain is not a per-tick log source.
	static bool bWasOverflowingAtClamp = false;
	if (bOverflowed)
	{
		const int32 PriorCapacity = Pool.GetCapacity();
		const int32 GrownTo = Pool.AutoGrowIfNeeded(Pool.GetLastFrameDemand());
		if (GrownTo > 0)
		{
			UE_LOGF(LogVisual, Warning, "DebugDraw label pool auto-grew %d -> %d (demand %d). Persist via UE.DebugDraw.Label.MaxSlots in DefaultEngine.ini to skip startup growth.",
				PriorCapacity, GrownTo, Pool.GetLastFrameDemand());
		}
		else if (!bWasOverflowingAtClamp)
		{
			UE_LOGF(LogVisual, Warning, "DebugDraw label pool overflowed at clamp (demand %d > capacity %d). Excess labels dropped. (Suppressing further per-frame logs until recovery.)",
				Pool.GetLastFrameDemand(), PriorCapacity);
			bWasOverflowingAtClamp = true;
		}
	}
	else
	{
		bWasOverflowingAtClamp = false;
	}

	if (GLogStats != 0)
	{
		UE_LOGF(LogVisual, Log, "DebugDraw label pool: demand=%d kept=%d capacity=%d overflowed=%d",
			Pool.GetLastFrameDemand(), Pool.GetLastFrameKept(), Pool.GetCapacity(), bOverflowed ? 1 : 0);
	}
}

} // namespace UE::DebugDraw

#else // UE_DEBUG_RENDERING_ENABLED

// Stub fallbacks for builds that disable debug rendering (e.g. Shipping server).
namespace UE::DebugDraw
{
	void InitLabelPool() {}
	void ShutdownLabelPool() {}
	void DrainLabelPool_GT() {}
}

#endif // UE_DEBUG_RENDERING_ENABLED
