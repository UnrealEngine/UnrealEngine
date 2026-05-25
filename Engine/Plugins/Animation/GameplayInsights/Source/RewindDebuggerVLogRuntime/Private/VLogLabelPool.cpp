// Copyright Epic Games, Inc. All Rights Reserved.

#include "VLogLabelPool.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "AutoRTFM.h"
#include "DebugDraw.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "VisualLogger/VisualLogger.h"
#include "VLogLabelEnqueue.h"

namespace UE::RewindDebugger::VLog
{

namespace Private
{
	// Per-frame slot reservation cap. Initial value comes from this CVar at module init; auto-grows on overflow up to MaxPoolSize.
	int32 GMaxLabelSlots = GDefaultMaxLabelSlots;
	FAutoConsoleVariableRef CVarMaxLabelSlots(
		TEXT("vislog.LabelPool.MaxSlots"),
		GMaxLabelSlots,
		TEXT("Per-frame slot reservation cap for the FVisualLogger immediate-render label pool.\n")
		TEXT("Bounds the worst-case allocation; the actual rendered count is separately capped by vislog.MaxLabelsPerFrame after culling.\n")
		TEXT("Auto-grows on overflow up to the [64, 256K] clamp; resize takes effect at the next frame boundary."),
		ECVF_Default);

	int32 GLogStats = 0;
	FAutoConsoleVariableRef CVarLogStats(
		TEXT("vislog.LabelPool.LogStats"),
		GLogStats,
		TEXT("If non-zero, log peak per-frame label demand + kept count + overflow status on each EndFrameSnapshot.\n")
		TEXT("Use to size vislog.LabelPool.MaxSlots / vislog.MaxLabelsPerFrame from real workloads."),
		ECVF_Default);

	// Soft minimum so vislog.LabelPool.MaxSlots=0 does not disable labels entirely.
	constexpr int32 MinPoolSize = 64;

	// Upper bound on auto-grow. Worst-case Storage residency depends on sizeof(TCHAR):
	//   Windows (TCHAR = wchar_t = 2 B): sizeof(FLabelEntry) ~= 24 (FVector) + 4 (FColor) + 4 (DescriptionLen)
	//     + 256 * 2 (Description) = 544 B. 256K * 544 = ~136 MB.
	//   Linux / Mac (TCHAR = wchar_t = 4 B): same but Description is 256 * 4 = 1024 B -> sizeof(FLabelEntry) ~= 1056 B.
	//     256K * 1056 = ~264 MB.
	// Matches the spirit of GMaxTextGlyphsClamp (bounded growth, not a hard memory ceiling). If Linux residency
	// is a concern, lower this clamp or switch the inline buffer to char16_t.
	constexpr int32 MaxPoolSize = 256 * 1024;

	FLabelPool GLabelPool;
} // namespace Private

FLabelPool& GetLabelPool()
{
	return Private::GLabelPool;
}

bool IsLabelPoolLogStatsEnabled()
{
	return Private::GLogStats != 0;
}

void FLabelPool::Init(const int32 MaxLabels)
{
	const int32 Clamped = FMath::Max(MaxLabels, Private::MinPoolSize);
	// Zero-init so an AutoRTFM rollback on a never-yet-written slot restores deterministic zeros (DescriptionLen=0 -> Drain reads an empty FStringView) instead of uninitialized memory.
	Storage.SetNumZeroed(Clamped);

	// Parallel flag array. Zero-init means "not pre-culled" by default; sized in lockstep with Storage.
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

	// Clear flags so a future Add at any slot starts with a clean pre-cull state.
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
		// Already at clamp; nothing more we can do.
		return 0;
	}
	// Zero the new tail for the same AutoRTFM-rollback reason Init() does.
	Storage.SetNumZeroed(NewCap);

	// Keep PreCulledFlags sized in lockstep with Storage; new tail defaults to "not pre-culled".
	PreCulledFlags.SetNumZeroed(NewCap);

	Private::GMaxLabelSlots = NewCap;
	return NewCap;
}

void FLabelPool::Add(const FVector& WorldLocation, const FColor& Color, const FStringView Description, const UE::DebugDraw::EFrustumCullPolicy FrustumCullPolicy)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_LabelPoolAdd);

	// Mirrors UE::DebugDraw::ReserveLineSlots' AutoRTFM pattern: the slot reservation is not rolled back on abort.
	// Closed-code scalar writes below roll back to the slot's last committed contents: a prior-frame entry (visible
	// as a duplicate label) or zeros from Init/AutoGrow (DescriptionLen=0 -> Drain emits an empty FStringView, no-op).
	// Acceptable for debug viz.
	const int32 Slot = AutoRTFM::Open([this]() -> int32
	{
		const int32 BaseSlot = WriteCursor.fetch_add(1, std::memory_order_relaxed);
		// int64 promotion guards against int32 wraparound under sustained over-cap reservations within a frame.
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

	// Defensive: DrainViaShaderText already clears recycled slots, but explicitly writing here keeps the flag deterministic on AutoRTFM rollback.
	PreCulledFlags[Slot] = (FrustumCullPolicy == UE::DebugDraw::EFrustumCullPolicy::Skip) ? 1 : 0;

	FLabelEntry& Entry = Storage[Slot];
	Entry.WorldLocation = WorldLocation;
	Entry.Color = Color;

	// Truncate to InlineDescriptionMax-1 leaving room for the null terminator.
	const int32 Copy = FMath::Min(Description.Len(), FLabelEntry::InlineDescriptionMax - 1);
	if (Copy > 0)
	{
		FMemory::Memcpy(Entry.Description, Description.GetData(), Copy * sizeof(TCHAR));
	}
	Entry.Description[Copy] = TEXT('\0');
	Entry.DescriptionLen = Copy;
}

void FLabelPool::EndFrameSnapshot(const UE::DebugDraw::FFrameContext& FrameContext, const int32 MaxLabelsKept, bool& bOutOverflowed)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_VLog_LabelPool_EndFrameSnapshot);

	// Contract: a previous Drain must have run; otherwise stale Storage indices would survive into this frame.
	checkSlow(Staging.IsEmpty());

	// Relaxed: synchronization with writers comes from the engine task-graph drain at OnEndFrame, not this atomic.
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

	// Stage (DistSq, StorageIndex) pairs so the sort moves 16-byte records, not full FLabelEntry copies.
	// Cull pipeline (cheapest first): optional distance guard, then frustum (skipped per-entry when the producer pre-culled against a known-correct view).
	Staging.Reserve(Count);
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		const FLabelEntry& Src = Storage[Idx];
		const double DistSq = FVector::DistSquared(Src.WorldLocation, CameraLocation);
		if (MaxDistanceSq > 0.0 && DistSq > MaxDistanceSq)
		{
			continue;
		}
		if (PreCulledFlags[Idx] == 0 && !FrameContext.IsInFrustum(Src.WorldLocation))
		{
			continue;
		}
		Staging.Emplace(DistSq, Idx);
	}

	// Keep-nearest top-N. When the cap binds, heapify (O(N)) + K pops (O(K log N)) beats a full sort over the uncullable set.
	// Pre-culled entries compete for the cap alongside live ones so replay's visible-label count matches runtime.
	// Staging is left sorted nearest-first; Drain iterates in reverse so the nearest label emits last and wins overlapping pixels under the AOT pass's alpha blend.
	auto LessByDistSq = [](const TPair<double, int32>& A, const TPair<double, int32>& B)
	{
		return A.Key < B.Key;
	};
	const bool bCapBinds = MaxLabelsKept > 0 && Staging.Num() > MaxLabelsKept;
	if (bCapBinds)
	{
		Staging.Heapify(LessByDistSq);

		// TInlineAllocator<256> matches the vislog.MaxLabelsPerFrame default; cap settings above 256 spill once per EndFrameSnapshot (frame-end bookkeeping, not per-label hot path).
		TArray<TPair<double, int32>, TInlineAllocator<256>> Kept;
		Kept.Reserve(MaxLabelsKept);
		for (int32 Idx = 0; Idx < MaxLabelsKept; ++Idx)
		{
			TPair<double, int32> Top;
			Staging.HeapPop(Top, LessByDistSq, EAllowShrinking::No);
			Kept.Add(MoveTemp(Top));
		}

		// Preserve Staging's heap allocation across frames.
		Staging.Reset();
		Staging.Append(Kept);
	}
	else
	{
		Staging.Sort(LessByDistSq);
	}

	// GetLastFrameKept reads this after DrainViaShaderText resets Staging.
	LastFrameKept = Staging.Num();

	// Cursor reset deferred to Drain: Staging holds indices into Storage which must stay stable.
}

void EnqueueLabel(const FVector& WorldLocation, const FColor& Color, const FStringView Description, const UE::DebugDraw::EFrustumCullPolicy FrustumCullPolicy)
{
	GetLabelPool().Add(WorldLocation, Color, Description, FrustumCullPolicy);
}

void FLabelPool::DrainViaShaderText(const float ScreenSizePx)
{
	// Clear flags up to the prior-frame cursor so recycled slots start clean next frame.
	// Done in both the empty-Staging early-out and the normal path because writes may have happened even if all were culled.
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

	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_VLog_LabelPool_DrainViaShaderText);

	// AlwaysOnTop so labels render as a 2D overlay above any WorldDepth-tier debug shape.
	// FColor::Black shadow runs in the text shader; eliminates the historical second Text() call per label.
	// Reverse iteration emits farthest-first; the AOT pass has no depth test so the nearest label (drawn last) wins overlapping pixels.
	// Per-entry bSkipFrustumCull tells Text() to honor the producer's pre-cull decision and avoid the CaptureFrameContext race.
	using namespace UE::DebugDraw;
	for (int32 Idx = Staging.Num() - 1; Idx >= 0; --Idx)
	{
		const TPair<double, int32>& Pair = Staging[Idx];
		const FLabelEntry& Entry = Storage[Pair.Value];
		const FStringView DescView(Entry.Description, Entry.DescriptionLen);
		const EFrustumCullPolicy EntryCullPolicy = (PreCulledFlags[Pair.Value] != 0)
			? EFrustumCullPolicy::Skip
			: EFrustumCullPolicy::Apply;
		// Fully qualified to disambiguate from any 'Text' symbol the unity build may pull into scope alongside the using-namespace above (e.g. via parallel .cpp files in the same translation unit).
		UE::DebugDraw::Text(Entry.WorldLocation, DescView, Entry.Color, ScreenSizePx, EDepthTest::AlwaysOnTop, FVector2f::ZeroVector, FColor::Black, EntryCullPolicy);
	}

	// Next EndFrameSnapshot asserts Staging.IsEmpty() at entry.
	Staging.Reset();
	ResetCursorAndFlags();
}

} // UE::RewindDebugger::VLog

#endif // UE_DEBUG_RENDERING_ENABLED
