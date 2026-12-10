// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"

#include "ServerPhysicsCatchUpSubsystem.generated.h"

/**
 * Catch-up physics time that a dedicated server clamped away by the game-thread delta-time clamp.
 *
 * AWorldSettings::FixupDeltaSeconds clamps the dilated frame delta to MaxUndilatedFrameTime (0.4s by default) before the physics accumulator sees it, and the excess is discarded with no counter and no recovery.
 * The server therefore drops physics frames after a 400+ms hitch which means clients simulate further ahead of the server than they already are.
 * 
 * With Networked Physics clients currently take about 2 seconds to correct such a hitch to get aligned to the server again time-dilation
 * During that time they have an increased resimulation depth which has cost CPU performance and increases network replication desync.
 *
 * This subsystem, captures the clamped time on the game thread and then makes it catch up the physics simulation over the next frames, this is much faster than having the clients do it so a 2 second correction goes down to about 300ms
 * Dedicated servers only, and disabled by default via p.ServerCatchUp.Enabled 0
 */
UCLASS(MinimalAPI)
class UServerPhysicsCatchUpSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

	//~ Begin FTickableGameObject interface
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject interface

	/** Physics time destroyed by a delta-time clamp and not yet re-simulated. */
	double GetDebtSeconds() const
	{
		return DebtSeconds;
	}

	/** True while the debt is at its cap, during which further dropped time is discarded rather than queued. */
	bool IsLockedDown() const
	{
		return bLockedDown;
	}

private:
	/** Restores the physics delta scale to 1 and clears the debt, so a torn-down world never leaves the clock scaled. */
	void ResetCatchUp();

	double DebtSeconds = 0.0;

	/** Set once the debt reaches its cap. While set, newly dropped time is discarded until the outstanding debt has been repaid in full. */
	bool bLockedDown = false;

	/** The time-scale to adjust the physics time accumulation with.
	 * Tickable objects run later in UWorld::Tick than FChaosScene::SetUpForFrame, so this is the scale that was applied to the physics time accumulator this tick.
	 */
	float AppliedDeltaTimeScale = 1.0f;
};
