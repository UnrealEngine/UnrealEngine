// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

class FShallowWaterConvergenceProbe;
class FTextureRenderTargetResource;
struct FShallowWaterConvergenceResult;

/** Tunables, mirrored from the river component's Convergence properties every update. */
struct FShallowWaterConvergenceSettings
{
	float SampleIntervalSeconds = 0.5f;
	float PlateauWindowSeconds = 5.f;
	float PlateauTolerance = 0.05f;
	int32 SamplesRequired = 4;
};

/** What the monitor currently believes about the sim, mirrored into the component's read-only properties. */
struct FShallowWaterConvergenceState
{
	/** Seconds (excluding paused time) since the sim last (re)started. */
	float ElapsedSeconds = 0.f;

	/** Latest mean |delta velocity| per wet texel per second, in cm/s^2. */
	float VelocityResidual = 0.f;

	/** Latest mean |delta depth| per wet texel per second, in cm/s. */
	float DepthResidual = 0.f;

	/** Largest drift over the fitted history (up to six windows) beyond what each series' own noise explains, relative
	 *  to the series level, across the residuals and the bulk state (whose drift is weighted up). Converged while this
	 *  stays within the tolerance. */
	float Change = 0.f;

	bool bConverged = false;
};

/** One reading, kept so the plateau test can compare recent windows. */
struct FShallowWaterConvergenceSample
{
	float Time = 0.f;
	float VelocityResidual = 0.f;
	float DepthResidual = 0.f;
	float MeanDepth = 0.f;
	float MeanSpeed = 0.f;
	float WetTexelCount = 0.f;
};

/**
 * Decides whether the live shallow water sim has reached a steady state: owns the GPU probe and declares convergence
 * once the residuals and the bulk state (mean depth, mean speed, wet area) show no drift beyond their own noise. The
 * rationale for the trend test lives with the constants in the .cpp. Game thread only.
 */
class FShallowWaterConvergenceMonitor
{
public:
	FShallowWaterConvergenceMonitor();
	~FShallowWaterConvergenceMonitor();

	/**
	 * Feed one frame: queue the GPU work and fold any finished readback into the state. Never blocks on the GPU,
	 * so results arrive a few frames late.
	 *
	 * @param SimGridResource	Render target the sim writes (RGBA16F: R=height, G=depth, B=velX, A=velY).
	 * @param DeltaSeconds		Time elapsed this frame. Pass 0 while the sim is paused.
	 */
	void Update(FTextureRenderTargetResource* SimGridResource, float DeltaSeconds, const FShallowWaterConvergenceSettings& Settings);

	/** Forget everything. Call whenever the sim restarts or its inputs change. */
	void Reset();

	const FShallowWaterConvergenceState& GetState() const { return State; }

	/** True only during the Update() that first reported convergence this run, so a notification fires once. */
	bool HasJustConverged() const { return bJustConverged; }

private:
	void ProcessResult(const FShallowWaterConvergenceResult& Result, float WindowSeconds, const FShallowWaterConvergenceSettings& Settings);

	TSharedPtr<FShallowWaterConvergenceProbe, ESPMode::ThreadSafe> Probe;
	TArray<FShallowWaterConvergenceSample> History;
	FShallowWaterConvergenceState State;
	int32 PlateauSamples = 0;
	int32 DriftingSamples = 0;
	bool bJustConverged = false;
	bool bConvergedReported = false;
	bool bWarnedNonFinite = false;
};

#endif // WITH_EDITOR
