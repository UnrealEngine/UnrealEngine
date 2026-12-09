// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceSlowClientRelaxation.h"

#include "CadenceLog.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

namespace
{
	float GCadencePerfPinnedDilationSeconds = 2.0f;
	FAutoConsoleVariableRef CVarPerfPinnedDilationSeconds(
		TEXT("cadence.Perf.PinnedDilationSeconds"),
		GCadencePerfPinnedDilationSeconds,
		TEXT("Client, variable frame: seconds the scene's network time scale must sit at np2.TimeDilationMax or np2.TimeDilationMin (the limits the server clamps the scale with; both sides must share them) before the slow-client relaxation engages, and seconds of neither that nor slow frames before it releases; 0 never engages on dilation."),
		ECVF_Default);

	float GCadencePerfSlowFrameMs = 30.0f;
	FAutoConsoleVariableRef CVarPerfSlowFrameMs(
		TEXT("cadence.Perf.SlowFrameMs"),
		GCadencePerfSlowFrameMs,
		TEXT("Client, variable frame: a frame whose game-thread time, without the resim it ran, is longer than this many milliseconds counts towards the slow-client relaxation: a game thread that cannot do about 33 frames a second on its own. A frame that is long only for its rendering, a frame cap or a resim does not count. Default 30."),
		ECVF_Default);

	int32 GCadenceDebugSlowFrameFromDelta = 0;
	FAutoConsoleVariableRef CVarDebugSlowFrameFromDelta(
		TEXT("cadence.Debug.SlowFrameFromDelta"),
		GCadenceDebugSlowFrameFromDelta,
		TEXT("Tests: 1 = a frame counts towards the slow-client relaxation by the longer of its world delta and its wall-clock length instead of its game-thread time, for a test fixture whose frames take no real time. Default 0."),
		ECVF_Cheat);

	float GCadencePerfSlowFrameSeconds = 1.0f;
	FAutoConsoleVariableRef CVarPerfSlowFrameSeconds(
		TEXT("cadence.Perf.SlowFrameSeconds"),
		GCadencePerfSlowFrameSeconds,
		TEXT("Client, variable frame: seconds of frames over cadence.Perf.SlowFrameMs before the slow-client relaxation engages; 0 never engages on frame time."),
		ECVF_Default);

	float GCadencePerfSlowSkipScale = 2.0f;
	FAutoConsoleVariableRef CVarPerfSlowSkipScale(
		TEXT("cadence.Perf.SlowSkipScale"),
		GCadencePerfSlowSkipScale,
		TEXT("Client, variable frame: while the slow-client relaxation is engaged, cadence.Resim.SkipWithinCm and .SkipWithinDeg are scaled by this (2 doubles them, 1 leaves them), so a client that cannot catch up skips the corrections it cannot keep.\n")
		TEXT("The aligned per-state check stays in place (cadence.VariableFrame.ResimAlways is not relaxed): a raw compare up to a frame apart would make a scaled tolerance meaningless."),
		ECVF_Default);
}

void FCadenceSlowClientRelaxation::Update(const UWorld& World, float OuterDt, double ForwardFrameSeconds, uint64 FrameNumber)
{
	static IConsoleVariable* MaxCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("np2.TimeDilationMax"));
	static IConsoleVariable* MinCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("np2.TimeDilationMin"));
	const FPhysScene* PhysScene = World.GetPhysicsScene();
	const double Scale = (PhysScene != nullptr) ? static_cast<double>(PhysScene->GetNetworkDeltaTimeScale()) : 1.0;
	/** Pinned: at the np2 limits, the engine's one setting that clamps the dilation on the server and is read here; a scale merely held away from 1 is the ordinary correction of a standing offset, not a pin, and a limit set to 1 is no limit. A trigger set to 0 is off: it neither engages the relaxation nor holds its release. */
	const double MaxScale = (MaxCVar != nullptr) ? static_cast<double>(MaxCVar->GetFloat()) : 1.0;
	const double MinScale = (MinCVar != nullptr) ? static_cast<double>(MinCVar->GetFloat()) : 1.0;
	const bool bPinned = GCadencePerfPinnedDilationSeconds > 0.0f
		&& ((MaxScale > 1.0 + 1e-3 && Scale >= MaxScale - 1e-3) || (MinScale < 1.0 - 1e-3 && Scale <= MinScale + 1e-3));
	/** The frame's length is the longer of its world delta and its wall-clock time since the last update, the latter capped as the engine caps a delta so one hitch or a debugger break is a long frame and not a second of overload: a fixed timestep keeps the delta constant while an overloaded client's frames overrun. */
	const AWorldSettings* Settings = World.GetWorldSettings();
	/** Never below twice the slow-frame threshold: a project that caps its deltas short still has frames that count as slow. */
	const double MaxFrameSeconds = FMath::Max((Settings != nullptr) ? static_cast<double>(Settings->MaxUndilatedFrameTime) : TNumericLimits<double>::Max(), 2.0 * static_cast<double>(GCadencePerfSlowFrameMs) * 0.001);
	const double NowRealSeconds = FPlatformTime::Seconds();
	const double RealDt = FMath::Min((LastUpdateRealSeconds > 0.0) ? NowRealSeconds - LastUpdateRealSeconds : static_cast<double>(OuterDt), MaxFrameSeconds);
	LastUpdateRealSeconds = NowRealSeconds;
	const double FrameSeconds = FMath::Max(FMath::Min(static_cast<double>(OuterDt), MaxFrameSeconds), RealDt);
	/** What is judged is the time the game thread spent in this world's frame, its own waits in it included, without the resim: what the engine waits for around it (the render thread's frame sync, a frame cap) and a resim's slices do not make a client slow; the clocks still advance by the frame's length. */
	const double JudgedSeconds = (GCadenceDebugSlowFrameFromDelta != 0) ? FrameSeconds : FMath::Min(FMath::Max(ForwardFrameSeconds, 0.0), MaxFrameSeconds);
	const bool bSlowFrame = GCadencePerfSlowFrameSeconds > 0.0f && JudgedSeconds * 1000.0 > static_cast<double>(GCadencePerfSlowFrameMs);
	PinnedSeconds = bPinned ? PinnedSeconds + FrameSeconds : 0.0;
	SlowFrameSeconds = bSlowFrame ? SlowFrameSeconds + FrameSeconds : 0.0;
	QuietSeconds = (!bPinned && !bSlowFrame) ? QuietSeconds + FrameSeconds : 0.0;
	const bool bEngage = (bPinned && PinnedSeconds >= GCadencePerfPinnedDilationSeconds) || (bSlowFrame && SlowFrameSeconds >= GCadencePerfSlowFrameSeconds);
	const bool bRelease = QuietSeconds >= FMath::Max(GCadencePerfPinnedDilationSeconds, 0.5f);
	if (!bEngaged && bEngage)
	{
		bEngaged = true;
		UE_CADENCE_LOG(Log, "Slow-client relaxation engaged at lf=%llu: network time scale %.3f for %.1f s, game-thread frames over %.0f ms for %.1f s; comparing against the thresholds, skip tolerances x%.1f.",
			(unsigned long long)FrameNumber, Scale, PinnedSeconds, GCadencePerfSlowFrameMs, SlowFrameSeconds, GCadencePerfSlowSkipScale);
	}
	else if (bEngaged && bRelease)
	{
		bEngaged = false;
		UE_CADENCE_LOG(Log, "Slow-client relaxation released at lf=%llu: network time scale %.3f and frames under %.0f ms for %.1f s.",
			(unsigned long long)FrameNumber, Scale, GCadencePerfSlowFrameMs, QuietSeconds);
	}
}

void FCadenceSlowClientRelaxation::NotePaused()
{
	LastUpdateRealSeconds = 0.0;
}

double FCadenceSlowClientRelaxation::SkipToleranceScale() const
{
	return bEngaged ? FMath::Max(1.0, static_cast<double>(GCadencePerfSlowSkipScale)) : 1.0;
}

void FCadenceSlowClientRelaxation::Reset()
{
	bEngaged = false;
	LastUpdateRealSeconds = 0.0;
	PinnedSeconds = 0.0;
	SlowFrameSeconds = 0.0;
	QuietSeconds = 0.0;
}
