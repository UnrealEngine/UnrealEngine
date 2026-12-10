// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "HAL/ThreadSafeCounter.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FRHICommandListImmediate;
class FRHIGPUBufferReadback;
class FTextureRenderTargetResource;
struct IPooledRenderTarget;

/** Raw reduction over two sim grid snapshots, still in texel units. */
struct FShallowWaterConvergenceResult
{
	/** Probe generation the sample was taken in; results from before a Reset() are stale. */
	int32 Generation = 0;

	/** Seconds (excluding paused time) elapsed between the two snapshots compared. */
	float IntervalSeconds = 0.f;

	/** Seconds (excluding paused time) from the probe's start, or last Reset(), to the moment this sample was taken. */
	float SampleTimeSeconds = 0.f;

	/** Texels wet in either snapshot: the set the delta sums run over. */
	uint32 WetTexelCount = 0;

	/** Texels wet in the current snapshot: the set the depth and speed sums describe. */
	uint32 CurrentWetTexelCount = 0;

	/** Texels holding a NaN or infinity in either snapshot. Excluded from every sum. */
	uint32 NonFiniteTexelCount = 0;

	/** Sum over wet texels of the magnitude of the velocity vector change, in cm/s. */
	double SumDeltaSpeed = 0.0;

	/** Sum over wet texels of the absolute depth change, in cm. */
	double SumDeltaDepth = 0.0;

	/** Sum over the current snapshot's wet texels of depth, in cm. */
	double SumDepth = 0.0;

	/** Sum over the current snapshot's wet texels of speed, in cm/s. */
	double SumSpeed = 0.0;
};

/**
 * Measures how much the live shallow water sim grid changed since a previous snapshot, entirely on the GPU with
 * a non-blocking readback, so the measurement never stalls the frame (a stall would perturb the sim being measured).
 *
 * Update() and Reset() are game thread only. Everything else runs on the render thread. Results are handed
 * back through PopResult().
 */
class FShallowWaterConvergenceProbe : public TSharedFromThis<FShallowWaterConvergenceProbe, ESPMode::ThreadSafe>
{
public:
	FShallowWaterConvergenceProbe();
	~FShallowWaterConvergenceProbe();

	/**
	 * Queue one frame of work: accumulate time, poll any finished readback and, once SampleIntervalSeconds has
	 * passed since the last snapshot, reduce the change against it and snapshot the grid again.
	 *
	 * @param SimGridResource	Render target the sim writes (RGBA16F: R=height, G=depth, B=velX, A=velY).
	 * @param DeltaSeconds		Time elapsed this frame. Pass 0 while the sim is paused.
	 */
	void Update(FTextureRenderTargetResource* SimGridResource, float DeltaSeconds, float SampleIntervalSeconds, float WetDepthThreshold);

	/** Discard the snapshot and any in-flight or queued results. Call whenever the sim restarts. */
	void Reset();

	/** Pops the oldest completed result of the current generation. Returns false when none is ready. */
	bool PopResult(FShallowWaterConvergenceResult& OutResult);

private:
	void Update_RenderThread(
		FRHICommandListImmediate& RHICmdList,
		FTextureRenderTargetResource* SimGridResource,
		int32 CommandGeneration,
		float DeltaSeconds,
		float SampleIntervalSeconds,
		float WetDepthThreshold);

	void PollReadback_RenderThread(int32 CommandGeneration);

	FThreadSafeCounter Generation;

	FCriticalSection ResultsLock;
	TArray<FShallowWaterConvergenceResult> CompletedResults;

	// Render thread only from here down.
	int32 RenderThreadGeneration = 0;
	TRefCountPtr<IPooledRenderTarget> PreviousGrid;
	TUniquePtr<FRHIGPUBufferReadback> Readback;
	bool bReadbackPending = false;
	uint32 PendingNumGroups = 0;
	float PendingIntervalSeconds = 0.f;
	float PendingSampleTimeSeconds = 0.f;
	float SecondsSinceSnapshot = 0.f;
	float ElapsedSeconds = 0.f;
};

#endif // WITH_EDITOR
