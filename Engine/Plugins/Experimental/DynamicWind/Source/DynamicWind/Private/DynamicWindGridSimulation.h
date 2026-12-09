// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DynamicWindParameters.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

#include "DynamicWindGridSimulation.generated.h"

class APawn;
class APlayerController;
class ULocalPlayer;
class UDynamicWindSubsystem;
class UGameInstance;
class UNiagaraComponent;
class UNiagaraDataChannelAsset;
class UNiagaraSystem;
class UTextureRenderTargetVolume;
class UWorld;

/**
 * Player-following volumetric wind simulation
 *
 * Niagara owns the simulation. It snaps its own grid origin to whole cells.  This class tracks 
 * the player and feeds that target location down, then forwards that matrix and velocity field to the subsystem's external-volume API.
 */
UCLASS()
class UDynamicWindGridSimulation : public UObject
{
	GENERATED_BODY()

public:
	/** True when the Dynamic Wind settings opt in via bEnabled. */
	static bool IsEnabled();

	/** Binds player tracking. Initialization runs from those bindings, not from here. */
	void Setup(UDynamicWindSubsystem& InOwner, UWorld& InWorld);

	void Shutdown();

	/** No-op until the simulation is spawned. */
	void Tick();

	/** See UDynamicWindSubsystem::InjectSingleFrameWindVelocity. */
	void InjectSingleFrameVelocity(const FVector& Position, const FVector& Velocity, float Divergence, float Radius);

	/** Inflow condition for the field. Retained if the simulation does not exist yet. */
	void SetGlobalWind(const FDynamicWindParameters& Parameters);

	/**
	 * Input to the sim as a 3D vector field RT. The caller is responsible for filling it.
	 */
	UTextureRenderTargetVolume* GetInputVolumeRT() const { return InputVolumeRT; }

	/**
	 * The velocity field the simulation writes, cm/s, with the transforms mapping its texture space [0, 1]
	 * to world and back. False until the simulation is running and has published its transforms.
	 */
	bool TryGetVelocityTexture(
		UTextureRenderTargetVolume*& OutVelocityTexture, FTransform& OutUVToWorld, FTransform& OutWorldToUV) const;

private:
	void ApplyGlobalWindToSim() const;

	/**
	 * Snaps the grid to the tracked location and pushes the whole-cell scroll offset. Split from Tick as
	 * the only viewpoint-dependent work: with no player the grid stops moving, but the volume
	 * registration still has to run. Requires the Niagara component.
	 */
	void UpdateGridMovement();

	/** Event driven, not polled: the controller, pawn, and asset load events all call this. */
	void TryInitialize();
	void CreateVolumeRTs();
	void InitializeSimParameters();

	/** The transforms the simulation publishes. False while it is inactive or has not written them. */
	bool TryGetPublishedTransforms(FTransform& OutUVToWorld, FTransform& OutWorldToUV) const;

	/** Registers or updates the external volume from the UV-to-world matrix the simulation exposes. */
	void UpdateVolumeFromSimTransform();

	/** Stops a stopped simulation's volume contributing wind at the last origin it reached. */
	void ReleaseVolumeIfSimulationInactive();

	/** The possessed non-spectator pawn, else the controller's view target. */
	APawn* GetTheMostRelevantPlayerPawn() const;
	APawn* GetNonSpectatorPawnFromWeakController() const;
	bool TryGetCameraLocation(FVector& OutLocation) const;

	/** Falls back to the camera so the grid keeps simulating while spectating or in a replay. */
	bool TryGetTrackedLocation(FVector& OutLocation) const;

	void WriteVelocityToNDC(const FVector& Position, const FVector& Velocity, float Divergence, float Radius) const;
	void FlushPendingVelocities();

	/** Starts tracking a local player, whether it existed at Setup or arrived afterwards. */
	void BindLocalPlayer(ULocalPlayer& InLocalPlayer);

	void OnLocalPlayerControllerBecomesValid(APlayerController* InPlayerController);

	/** Watches the count: one registered volume cannot express splitscreen, and 0->1 needs binding. */
	void OnLocalPlayerAdded(ULocalPlayer* InLocalPlayer);

	/**
	 * Clears tracking when the player we follow is removed. Needed because a removed ULocalPlayer stays
	 * valid until a later collection, so the weak pointer cannot tell "still ours" from "gone" - and the
	 * add event for a replacement fires long before any GC would.
	 */
	void OnLocalPlayerRemoved(ULocalPlayer* InLocalPlayer);

	/** Second init trigger: a controller can arrive before it has a pawn or camera manager. */
	UFUNCTION()
	void OnLocalPlayerPawnBecomesValid(APawn* OldPawn, APawn* NewPawn);

	UPROPERTY(Transient)
	TObjectPtr<UDynamicWindSubsystem> WindSubsystem;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> NiagaraWindGridSimulation;

	/** The single volume registered with the external-volume API. Written by the simulation. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTargetVolume> OutputVolumeRT;

	/** Read by the simulation as an input velocity. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTargetVolume> InputVolumeRT;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraDataChannelAsset> WindInjectionNDC;

	/** Keeps the loaded system resident: the streamable handle is released once loading finishes. */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> LoadedGridTemplate;

	TWeakObjectPtr<UWorld> WeakWorld;
	TWeakObjectPtr<APlayerController> WeakPlayerController;

	/** Both held only so Shutdown can unbind events that outlive this object. */
	TWeakObjectPtr<ULocalPlayer> WeakLocalPlayer;
	TWeakObjectPtr<UGameInstance> WeakGameInstance;

	FDynamicWindSimulationVolumeHandle VolumeHandle;

	bool bInitialized = false;
	bool bAssetLoadRequested = false;

	/** Separates "still streaming" from "loaded but null", which a soft pointer alone cannot. */
	bool bAssetLoadCompleted = false;

	/**
	 * Niagara's reset tick drops a write landing on the activation frame, so velocities queued while
	 * inactive flush a tick after it goes active. Detected as a transition, since it can happen more
	 * than once.
	 */
	bool bWasSimulationActive = false;
	bool bFlushPendingVelocitiesNextTick = false;

	struct FPendingVelocity
	{
		FVector Position	= FVector::ZeroVector;
		FVector Velocity	= FVector::ZeroVector;
		float   Divergence	= 0.0f;
		float   Radius		= 0.0f;
	};

	TArray<FPendingVelocity> PendingVelocities;

	/** Member var because UpdateWindParameters usually runs before the simulation exists. */
	FDynamicWindParameters GlobalWind;
};
