// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolCallAsyncResultJson.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "StatsToolset.generated.h"

/**
 * Async result for UStatsToolset::GetFrameTree — a captured stat frame as
 * a nested tree of {Name, InclusiveMs, ExclusiveMs, Children?} nodes.
 */
UCLASS(BlueprintType, MinimalAPI)
class UStatsFrameTreeResult : public UToolCallAsyncResultJson
{
	GENERATED_BODY()

public:
	virtual TSharedRef<FJsonObject> MakeJsonSchema() const override;
};

/**
 * Snapshot of per-frame timings — the same numbers `stat unit` displays.
 * Compare per-thread and GPU times against FrameMs to identify which
 * subsystem is gating frame rate.
 */
USTRUCT(BlueprintType)
struct FFrameTimings
{
	GENERATED_BODY()

	/** Total frame time in ms (wall-clock between frames). */
	UPROPERTY(BlueprintReadOnly, Category = "StatsToolset")
	float FrameMs = 0.f;

	/** Game thread ms — actor ticks, blueprint VM, gameplay code. */
	UPROPERTY(BlueprintReadOnly, Category = "StatsToolset")
	float GameThreadMs = 0.f;

	/** Render thread (draw thread) ms — culling, draw call submission. */
	UPROPERTY(BlueprintReadOnly, Category = "StatsToolset")
	float RenderThreadMs = 0.f;

	/** RHI thread ms. 0 with single-threaded RHI. */
	UPROPERTY(BlueprintReadOnly, Category = "StatsToolset")
	float RhiThreadMs = 0.f;

	/** GPU frame ms — time executing submitted work on the GPU. */
	UPROPERTY(BlueprintReadOnly, Category = "StatsToolset")
	float GpuMs = 0.f;
};

/**
 * CPU performance telemetry from Unreal's stats system. Provides a snapshot
 * of high-level frame timings (game/render/RHI/GPU thread costs) and a
 * captured per-scope timing tree for the latest frame.
 */
UCLASS(BlueprintType, MinimalAPI)
class UStatsToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Reads the engine's per-frame timing globals once (no smoothing — usually
	 * the previous frame).
	 *
	 * @return Wall-clock frame time plus per-thread and GPU times for the most
	 *         recently completed frame.
	 */
	UFUNCTION(meta = (AIRuntimeCallable), Category = "StatsToolset")
	static FFrameTimings GetFrameTimings();

	/**
	 * Captures the latest stat frame as a nested tree. Siblings sorted
	 * most-expensive first. Top-level entries are typically thread roots
	 * (GameThread, RenderThread). On leaves, ExclusiveMs equals InclusiveMs.
	 *
	 * @param MinInclusiveMs  Drop nodes (and subtrees) below this. 0 = full tree.
	 * @return Async result that completes with the captured tree, or an empty
	 *         array if STATS is compiled out.
	 */
	UFUNCTION(meta = (AIRuntimeCallable), Category = "StatsToolset")
	static UStatsFrameTreeResult* GetFrameTree(float MinInclusiveMs = 0.05f);
};
