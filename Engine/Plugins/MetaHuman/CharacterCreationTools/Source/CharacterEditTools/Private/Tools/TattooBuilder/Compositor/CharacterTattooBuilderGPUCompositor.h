// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorCompletions.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTimings.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"

namespace UE::CharacterEditTools::Tattoo::Private
{
	struct FGPUCompositorRenderState;
}

/**
 * RDG backend: one graph per request, enqueued in order on the render thread (the last submission wins on the shared targets).
 * Per surface without stamps whose targets hold this compositor's previous update of them (dirty-rect history, keyed by the Color
 * target and its TargetGeneration): only the region the changed layers can reach is recomposited, or nothing when nothing changed.
 * Otherwise per surface: clear P/W/M; without stamps the plain UV graph (batched accumulate over each batch's pixel rect, then for
 * Transfer surfaces gather through the dilated source pixel-id map and transfer raster into mesh UV); with stamps the ordered graph
 * (UV runs and stamps by StackIndex; Transfer surfaces transfer each UV run and merge it, mixed_baker); then the target-side gather
 * (Transfer), the skin mask gather (when requested) and the resolve into the persistent Color/Alpha targets (resampled when their
 * size differs from the composite resolution). Transfer corners, dilated pixel-id maps (at most 2 resolutions per object, idle ones
 * dropped, none kept for requests with bCacheCoverage false, the ones the last submit did not use dropped after IdlePruneSeconds
 * without submits) and stamp buffers (patches, occluders, triangle lists, surface geometry; weak-keyed LRU) are cached on the render thread. InOnDone runs on the game thread once the GPU finished the graph
 * (fence / timestamp query polled every game-thread tick, or in Flush()).
 */
class FCharacterTattooBuilderGPUCompositor final : public ICharacterTattooBuilderCompositor
{
public:
	FCharacterTattooBuilderGPUCompositor();
	virtual ~FCharacterTattooBuilderGPUCompositor() override;

	//~ Begin ICharacterTattooBuilderCompositor
	virtual ECharacterTattooBuilderBackend GetBackend() const override;
	virtual void Submit(FCharacterTattooBuilderCompositeRequest&& InRequest, FOnCharacterTattooBuilderCompositeDone InOnDone) override;
	virtual void CancelBefore(int64 InRevision) override;
	virtual void Flush() override;
	//~ End ICharacterTattooBuilderCompositor

	/** Benchmarks: adds GPU timestamps between the stages of later submissions (GetLastStageTimings). */
	void SetCollectStageTimings(bool bInCollect);

	/** Stage timings of the last completed request (after Flush). */
	const FCharacterTattooBuilderStageTimings& GetLastStageTimings() const;

	/** Drops the cached transfer buffers, pixel-id maps, stamp buffers and dirty-rect histories (cold benchmark runs, backend switch, shutdown). */
	virtual void ResetCaches() override;

	/** Render-thread cache occupancy (for tests); flushes rendering commands. */
	struct FCacheStats
	{
		int32 CoverageMaps = 0;
		int32 MaxResolutionsPerObject = 0;
		int32 LargestResolution = 0;
		int32 StampBuffers = 0;
		/** Targets with a dirty-rect history. */
		int32 Histories = 0;
		/** Cumulative surface updates by path (full recomposite / dirty rect / unchanged, nothing rendered) and pixels resolved and accumulated (x1024); 0 in Shipping. */
		int64 FullSurfaces = 0;
		int64 DirtySurfaces = 0;
		int64 SkippedSurfaces = 0;
		int64 ResolvedKPixels = 0;
		int64 AccumulatedKPixels = 0;
		/** Stamp input buffers uploaded so far (cache misses: patches, occluders, triangle lists, surface geometry) and their bytes. */
		uint64 BufferUploads = 0;
		uint64 BufferUploadBytes = 0;
	};
	FCacheStats GetCacheStats() const;

	/** True if the GPU backend can render on this RHI (the factory falls back to the CPU backend otherwise). */
	static bool IsAvailable();

private:
	bool Tick(float InDeltaTime);

	TSharedRef<UE::CharacterEditTools::Tattoo::Private::FCompositorCompletions> Completions;
	TSharedPtr<UE::CharacterEditTools::Tattoo::Private::FGPUCompositorRenderState> RenderState;
	FTSTicker::FDelegateHandle TickerHandle;
	bool bCollectStageTimings = false;
	/** Game-thread time of the last Submit (0 = none) and whether the idle prune after it already ran. */
	double LastSubmitSeconds = 0.0;
	bool bIdlePruned = false;
};
