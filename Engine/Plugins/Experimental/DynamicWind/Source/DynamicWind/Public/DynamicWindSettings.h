// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "DynamicWindSettings.generated.h"

class UNiagaraDataChannelAsset;
class UNiagaraSystem;

/** Resolution and world-space extent of a wind simulation grid. */
USTRUCT()
struct FDynamicWindGridLevelParameters
{
	GENERATED_BODY()

	/**
	 * Cell resolution along the longest axis.
	 */
	UPROPERTY(EditAnywhere, Category = "Dynamic Wind Grid Simulation", meta = (ClampMin = "1"))
	int32 ResolutionMaxAxis = 64;

	/** World-space extent this grid covers, in centimetres. */
	UPROPERTY(EditAnywhere, Category = "Dynamic Wind Grid Simulation", meta = (ClampMin = "1.0"))
	FVector WorldSize = FVector(6400.0, 6400.0, 3200.0);

	/**
	 * Cell size in centimeters
	 */
	DYNAMICWIND_API double GetCellSize() const;
};

/**
 * Project settings for the player-following wind simulation grid.
 */
UCLASS(MinimalAPI, config = Engine, defaultconfig, meta = (DisplayName = "Dynamic Wind"))
class UDynamicWindSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	DYNAMICWIND_API UDynamicWindSettings();

	DYNAMICWIND_API virtual FName GetCategoryName() const override;

	/**
	 * Master switch for the player-following wind grid, -0ff by default.
	 *
	 * Turning it off mid-session tears the grid down on the next tick. Turning it on takes effect on the
	 * next level load, as the grid is created at world begin play.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Dynamic Wind Grid Simulation")
	bool bEnabled = false;

	/** Grid3D system that simulates the wind field and writes the output volume render target. */
	UPROPERTY(Config, EditAnywhere, Category = "Dynamic Wind Grid Simulation")
	TSoftObjectPtr<UNiagaraSystem> WindGridNiagaraSystem;

	/** The volume handed to Niagara that filled with the simualted velocity field. */
	UPROPERTY(Config, EditAnywhere, Category = "Dynamic Wind Grid Simulation")
	FDynamicWindGridLevelParameters OutputVolume;

	/** Fraction of the Z extent below the tracked pawn. Biased low: foliage lives near the ground. */
	UPROPERTY(Config, EditAnywhere, Category = "Dynamic Wind Grid Simulation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float VerticalAnchorFraction = 0.25f;

	/** Channel gameplay writes to in order to add velocity to the wind field. Read by the sim on GPU. */
	UPROPERTY(Config, EditAnywhere, Category = "Dynamic Wind Grid Simulation")
	TSoftObjectPtr<UNiagaraDataChannelAsset> WindInjectionNDC;
};
