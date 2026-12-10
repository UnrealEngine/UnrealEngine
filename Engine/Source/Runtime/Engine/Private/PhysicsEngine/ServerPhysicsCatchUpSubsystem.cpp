// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ServerPhysicsCatchUpSubsystem.h"

#include "Chaos/ChaosScene.h"
#include "Chaos/Framework/PhysicsSolverBase.h"
#include "ChaosLog.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

namespace ServerPhysicsCatchUpCVars
{
	bool bEnabled = false;
	FAutoConsoleVariableRef CVarEnabled(TEXT("p.ServerCatchUp.Enabled"), bEnabled,
		TEXT("Let a dedicated server catch up physics time that a game-thread delta-time clamp destroyed."));

	float MaxDebtMs = 500.0f;
	FAutoConsoleVariableRef CVarMaxDebtMs(TEXT("p.ServerCatchUp.MaxDebtMs"), MaxDebtMs,
		TEXT("Largest amount of destroyed physics time the server will try to catch up. On reaching this the debt locks down: further dropped time is discarded until the outstanding debt has been repaid in full."));

	int32 MaxExtraStepsPerFrame = 2;
	FAutoConsoleVariableRef CVarMaxExtraStepsPerFrame(TEXT("p.ServerCatchUp.MaxExtraStepsPerFrame"), MaxExtraStepsPerFrame,
		TEXT("Extra fixed physics steps per game frame used to repay the debt."));

	float MaxDeltaTimeScale = 4.0f;
	FAutoConsoleVariableRef CVarMaxDeltaTimeScale(TEXT("p.ServerCatchUp.MaxDeltaTimeScale"), MaxDeltaTimeScale,
		TEXT("Hard ceiling on the game-thread delta-time scale used for repayment."));

	bool bCreditClientTimeDilation = true;
	FAutoConsoleVariableRef CVarCreditClientTimeDilation(TEXT("p.ServerCatchUp.CreditClientTimeDilation"), bCreditClientTimeDilation,
		TEXT("Count the catch-up the clients are already doing via time dilation against the debt, so the server only repays the remainder. Without this both sides correct the same gap and clients can end up behind the server, or with a thinner input buffer than the connection needs."));

	int32 DebugLog = 0;
	FAutoConsoleVariableRef CVarDebugLog(TEXT("p.ServerCatchUp.DebugLog"), DebugLog,
		TEXT("Log dropped / debt / repaid / lockdown per frame. 0 = off, 1 = only frames that dropped or repaid time, 2 = every frame."));
}

bool UServerPhysicsCatchUpSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Only worlds that can actually be a dedicated server
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UServerPhysicsCatchUpSubsystem::Deinitialize()
{
	ResetCatchUp();

	Super::Deinitialize();
}

TStatId UServerPhysicsCatchUpSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UServerPhysicsCatchUpSubsystem, STATGROUP_Tickables);
}

void UServerPhysicsCatchUpSubsystem::ResetCatchUp()
{
	DebtSeconds = 0.0;
	bLockedDown = false;

	if (AppliedDeltaTimeScale != 1.0f)
	{
		if (const UWorld* World = GetWorld())
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				PhysScene->SetNetworkDeltaTimeScale(1.0f);
			}
		}

		AppliedDeltaTimeScale = 1.0f;
	}
}

void UServerPhysicsCatchUpSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const UWorld* World = GetWorld();

	// Per-world net mode, not IsRunningDedicatedServer(): that global is false in single-process PIE even for the world acting as the dedicated server
	if (World == nullptr || World->GetNetMode() != ENetMode::NM_DedicatedServer)
	{
		return;
	}

	FPhysScene* PhysScene = World->GetPhysicsScene();
	if (PhysScene == nullptr)
	{
		return;
	}

	if (!ServerPhysicsCatchUpCVars::bEnabled)
	{
		ResetCatchUp();
		return;
	}

	const Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver();
	const double AsyncDtSeconds = (Solver != nullptr) ? (double)Solver->GetAsyncDeltaTime() : 0.0;
	if (AsyncDtSeconds <= UE_DOUBLE_SMALL_NUMBER)
	{
		// Not running a fixed physics timestep, so there are no fixed steps to catch up
		ResetCatchUp();
		return;
	}

	const AWorldSettings* WorldSettings = World->GetWorldSettings();
	const double DilationScale = (WorldSettings != nullptr) ? (double)WorldSettings->GetEffectiveTimeDilation() : 1.0;

	const double UnclampedSeconds = FApp::GetDeltaTime() * DilationScale;
	const double ClampedSeconds = (double)World->GetDeltaSeconds();

	// FChaosScene::SetUpForFrame runs earlier in UWorld::Tick than tickable objects, so ClampedSeconds has already been added to the physics accumulator with the previous frames AppliedDeltaTimeScale.
	// Calculate how much we actually caught up this frame and remove that from the debt
	const double ServerCaughtUpSeconds = FMath::Max(0.0, ClampedSeconds * ((double)AppliedDeltaTimeScale - 1.0));

	// Also calculate how much clients are expected to have caught up this frame and remove that from the debt (else the catch up can overshoot and put clients behind the server)
	double ClientCaughtUpSeconds = 0.0;
	if (ServerPhysicsCatchUpCVars::bCreditClientTimeDilation && DebtSeconds > 0.0)
	{
		static IConsoleVariable* CVarTimeDilationMin = IConsoleManager::Get().FindConsoleVariable(TEXT("np2.TimeDilationMin"));
		const double ClientDilation = (CVarTimeDilationMin != nullptr) ? (double)CVarTimeDilationMin->GetFloat() : 1.0;

		ClientCaughtUpSeconds = ClampedSeconds * FMath::Max(0.0, 1.0 - ClientDilation);
	}

	const double CaughtUpSeconds = ServerCaughtUpSeconds + ClientCaughtUpSeconds;
	if (CaughtUpSeconds > 0.0)
	{
		DebtSeconds = FMath::Max(0.0, DebtSeconds - CaughtUpSeconds);
		if (DebtSeconds <= 0.0)
		{
			bLockedDown = false;
		}
	}

	// Calculate how much we dropped this frame, if any, and add that to the debt
	const double MaxDebtSeconds = FMath::Max(0.0f, ServerPhysicsCatchUpCVars::MaxDebtMs) / 1000.0;
	const double DroppedSeconds = FMath::Max(0.0, UnclampedSeconds - ClampedSeconds);

	if (DroppedSeconds > UE_DOUBLE_KINDA_SMALL_NUMBER && !bLockedDown)
	{
		DebtSeconds += DroppedSeconds;
		if (DebtSeconds >= MaxDebtSeconds)
		{
			DebtSeconds = MaxDebtSeconds;
			bLockedDown = true;
		}
	}

	// Do not catch up on a frame that itself dropped time.
	const bool bFrameWasHealthy = DroppedSeconds <= UE_DOUBLE_KINDA_SMALL_NUMBER;

	float NewDeltaTimeScale = 1.0f;
	double RepayThisFrameSeconds = 0.0;

	// If there is debt and this frame was healthy, calculate the time scale to set on the physics accumulator
	if (DebtSeconds > 0.0 && bFrameWasHealthy && ClampedSeconds > UE_DOUBLE_SMALL_NUMBER)
	{
		const double BudgetSeconds = FMath::Max(0, ServerPhysicsCatchUpCVars::MaxExtraStepsPerFrame) * AsyncDtSeconds;
		RepayThisFrameSeconds = FMath::Min(DebtSeconds, BudgetSeconds);

		if (RepayThisFrameSeconds > 0.0)
		{
			// Expressed as a scale because FChaosScene::SetNetworkDeltaTimeScale is the only public route into
			// the physics accumulator, and it multiplies the physics delta alone. Next frame's delta is
			// estimated as this frame's; the settle above corrects whatever it actually turns out to be.
			NewDeltaTimeScale = (float)(1.0 + (RepayThisFrameSeconds / ClampedSeconds));
			NewDeltaTimeScale = FMath::Clamp(NewDeltaTimeScale, 1.0f, FMath::Max(1.0f, ServerPhysicsCatchUpCVars::MaxDeltaTimeScale));
		}
	}

	// Set the time scale on the physics accumulator
	PhysScene->SetNetworkDeltaTimeScale(NewDeltaTimeScale);
	AppliedDeltaTimeScale = NewDeltaTimeScale;

	const bool bInteresting = DroppedSeconds > UE_DOUBLE_KINDA_SMALL_NUMBER || CaughtUpSeconds > 0.0 || DebtSeconds > 0.0;
	UE_CLOGF(ServerPhysicsCatchUpCVars::DebugLog >= 2
		|| (ServerPhysicsCatchUpCVars::DebugLog == 1 && bInteresting), LogChaos, Warning,
		"[ServerCatchUp] Unclamped=%.2fms Clamped=%.2fms Dropped=%.2fms CaughtUpServer=%.2fms CaughtUpClients=%.2fms Debt=%.2fms LockedDown=%d NextScale=%.3f",
		UnclampedSeconds * 1000.0, ClampedSeconds * 1000.0, DroppedSeconds * 1000.0,
		ServerCaughtUpSeconds * 1000.0, ClientCaughtUpSeconds * 1000.0, DebtSeconds * 1000.0,
		bLockedDown ? 1 : 0, NewDeltaTimeScale);
}
