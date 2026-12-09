// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicWindGridSimulation.h"

#include "DynamicWindLog.h"
#include "DynamicWindSettings.h"
#include "DynamicWindSubsystem.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpectatorPawn.h"
#include "NiagaraComponent.h"
#include "NiagaraDataChannelAccessor.h"
#include "NiagaraDataChannelAsset.h"
#include "NiagaraDataChannelFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DynamicWindGridSimulation)

namespace
{
	TAutoConsoleVariable<int32> CVarDynamicWindGridMaxPendingVelocities(
		TEXT("DynamicWind.Grid.MaxPendingVelocities"),
		64,
		TEXT("Cap on single-frame velocities queued while the wind grid simulation is not yet running. ")
		TEXT("Bounds the queue if the simulation never starts; the oldest entries are dropped."));

	/** The simulation writes centimeters per second. */
	constexpr float DynamicWindGridVelocityToMeters = 0.01f;

	// Niagara user parameters driven from here.
	const FName NameResolutionMaxAxis		= FName("ResolutionMaxAxis");
	const FName NameGlobalWindDirection		= FName("GlobalWindDirection");
	const FName NameGlobalWindSpeed			= FName("GlobalWindSpeed");
	const FName NameOutputVolumeRT			= FName("VelocityRT");
	const FName NameInputVolumeRT			= FName("InputVelocityRT");
	const FName NameWorldGridSize			= FName("WorldSpaceSize");		
	const FName NameGridMotionOffsetIndexX	= FName("GridMotionOffsetIndexX");
	const FName NameGridMotionOffsetIndexY	= FName("GridMotionOffsetIndexY");
	const FName NameGridMotionOffsetIndexZ	= FName("GridMotionOffsetIndexZ");

	/** Niagara array of transform matrices; element 0 is the grid's UV-to-world, 1 is world-to-UV. */
	const FName NameGridTransform			= FName("Transforms");
	constexpr int32 GridTransformUVToWorldIndex = 0;
	constexpr int32 GridTransformWorldToUVIndex = 1;

	// Velocity data channel variables.
	const FName NamePosition				= FName("Position");
	const FName NameVelocity				= FName("Velocity");
	const FName NameDivergence				= FName("Divergence");
	const FName NameRadius					= FName("Radius");
}

bool UDynamicWindGridSimulation::IsEnabled()
{
	return GetDefault<UDynamicWindSettings>()->bEnabled;
}

void UDynamicWindGridSimulation::Setup(UDynamicWindSubsystem& InOwner, UWorld& InWorld)
{
	WindSubsystem = &InOwner;
	WeakWorld = &InWorld;

	UGameInstance* GameInstance = InWorld.GetGameInstance();
	const TArray<ULocalPlayer*> LocalPlayers = GameInstance != nullptr
		? GameInstance->GetLocalPlayers()
		: TArray<ULocalPlayer*>();

	// The local player set changes long after this runs, so it is watched rather than sampled.
	if (GameInstance != nullptr)
	{
		WeakGameInstance = GameInstance;
		GameInstance->OnLocalPlayerAddedEvent.AddUObject(this, &UDynamicWindGridSimulation::OnLocalPlayerAdded);
		GameInstance->OnLocalPlayerRemovedEvent.AddUObject(this, &UDynamicWindGridSimulation::OnLocalPlayerRemoved);
	}

	// Splitscreen would need one grid per view, which a single registered volume cannot express.
	if (LocalPlayers.Num() > 1)
	{
		UE_LOGF(LogDynamicWind, Warning, "Wind grid simulation is disabled during splitscreen");
		return;
	}

	if (LocalPlayers.Num() == 1 && LocalPlayers[0] != nullptr)
	{
		BindLocalPlayer(*LocalPlayers[0]);
	}
}

void UDynamicWindGridSimulation::BindLocalPlayer(ULocalPlayer& InLocalPlayer)
{
	WeakLocalPlayer = &InLocalPlayer;

	if (APlayerController* Controller = InLocalPlayer.GetPlayerController(WeakWorld.Get()))
	{
		OnLocalPlayerControllerBecomesValid(Controller);
	}

	InLocalPlayer.OnPlayerControllerChanged().RemoveAll(this);
	InLocalPlayer.OnPlayerControllerChanged().AddUObject(
		this, &UDynamicWindGridSimulation::OnLocalPlayerControllerBecomesValid);
}

void UDynamicWindGridSimulation::OnLocalPlayerControllerBecomesValid(APlayerController* InPlayerController)
{
	if (InPlayerController == nullptr)
	{
		return;
	}

	// Unbind the outgoing controller. Guarded: null on the first call, stale if it was already collected.
	if (APlayerController* PreviousController = WeakPlayerController.Get())
	{
		PreviousController->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnLocalPlayerPawnBecomesValid);
	}

	WeakPlayerController = InPlayerController;

	InPlayerController->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnLocalPlayerPawnBecomesValid);
	InPlayerController->OnPossessedPawnChanged.AddDynamic(this, &ThisClass::OnLocalPlayerPawnBecomesValid);

	TryInitialize();
}

void UDynamicWindGridSimulation::OnLocalPlayerAdded(ULocalPlayer* InLocalPlayer)
{
	const UGameInstance* GameInstance = WeakGameInstance.Get();
	if (GameInstance == nullptr)
	{
		return;
	}

	const int32 NumLocalPlayers = GameInstance->GetLocalPlayers().Num();

	// Splitscreen arrived after setup. Tearing down is the honest outcome: one grid following one of two
	// views would apply that view's wind to both, and the volume registration cannot express two.
	if (NumLocalPlayers > 1)
	{
		UE_LOGF(LogDynamicWind, Warning,
			"A second local player joined; tearing down the wind grid simulation for splitscreen");

		// Routed through the subsystem so it drops its reference too. Shutting ourselves down would leave
		// it ticking a dead object for the rest of the session.
		if (UDynamicWindSubsystem* Subsystem = WindSubsystem)
		{
			Subsystem->ShutdownGridSimulation();
		}
		return;
	}

	// The first local player arriving after Setup ran. Setup binds player tracking only when a local
	// player already exists, so without this the grid would stay dead for the session.
	if (NumLocalPlayers == 1 && InLocalPlayer != nullptr && !WeakLocalPlayer.IsValid())
	{
		BindLocalPlayer(*InLocalPlayer);
	}
}

void UDynamicWindGridSimulation::OnLocalPlayerRemoved(ULocalPlayer* InLocalPlayer)
{
	if (InLocalPlayer == nullptr || WeakLocalPlayer.Get() != InLocalPlayer)
	{
		return;
	}

	// Removal does not destroy the ULocalPlayer, so the weak pointer stays valid and would make the
	// rebind guard in OnLocalPlayerAdded skip a replacement player - leaving the grid bound to a dead
	// controller with no further event able to correct it.
	InLocalPlayer->OnPlayerControllerChanged().RemoveAll(this);
	WeakLocalPlayer.Reset();

	if (APlayerController* Controller = WeakPlayerController.Get())
	{
		Controller->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnLocalPlayerPawnBecomesValid);
	}
	WeakPlayerController.Reset();
}

void UDynamicWindGridSimulation::OnLocalPlayerPawnBecomesValid(APawn* OldPawn, APawn* NewPawn)
{
	if (NewPawn != nullptr)
	{
		TryInitialize();
	}
}

void UDynamicWindGridSimulation::SetGlobalWind(const FDynamicWindParameters& Parameters)
{
	GlobalWind = Parameters;
	ApplyGlobalWindToSim();
}

void UDynamicWindGridSimulation::ApplyGlobalWindToSim() const
{
	if (NiagaraWindGridSimulation == nullptr)
	{
		return;
	}

	NiagaraWindGridSimulation->SetVariableVec3(NameGlobalWindDirection, GlobalWind.WindDirection);
	NiagaraWindGridSimulation->SetVariableFloat(NameGlobalWindSpeed, GlobalWind.WindSpeed);
}

void UDynamicWindGridSimulation::Tick()
{
	// Initialization is event driven - the player controller and pawn events and the asset load
	// delegate all call TryInitialize - so there is nothing to poll for here.
	if (NiagaraWindGridSimulation == nullptr)
	{
		return;
	}

	// Only the movement needs a viewpoint. The release below must still run without one - an untrackable
	// player is the extreme case of having walked away from a stale volume.
	UpdateGridMovement();

	UpdateVolumeFromSimTransform();
	ReleaseVolumeIfSimulationInactive();

	const bool bIsSimulationActive = NiagaraWindGridSimulation->IsActive();

	// Consumed before armed, so there is always a full tick between the two. Doing both in one pass would
	// put the write on the activation frame, where Niagara's reset tick drops it.
	if (bFlushPendingVelocitiesNextTick && bIsSimulationActive)
	{
		bFlushPendingVelocitiesNextTick = false;
		FlushPendingVelocities();
	}

	// Armed on every transition, not just the first, or a later queue is stranded.
	if (bIsSimulationActive && !bWasSimulationActive)
	{
		bFlushPendingVelocitiesNextTick = true;
	}
	bWasSimulationActive = bIsSimulationActive;
}

void UDynamicWindGridSimulation::UpdateGridMovement()
{
	FVector TrackedLocation = FVector::ZeroVector;
	if (!TryGetTrackedLocation(TrackedLocation))
	{
		return;
	}

	const double WorldCellSize = GetDefault<UDynamicWindSettings>()->OutputVolume.GetCellSize();

	// GridSnap tolerates a zero grid; the division below does not. A degenerate world size reaches here
	// from config, where ClampMin does not apply, and would make the offset NaN.
	if (WorldCellSize <= 0.0)
	{
		return;
	}

	const FVector OldWorldLocation = NiagaraWindGridSimulation->GetComponentLocation();
	const FVector GridSnappedWorldLocation = TrackedLocation.GridSnap(WorldCellSize);

	const FVector OffsetInCells = (GridSnappedWorldLocation - OldWorldLocation) / WorldCellSize;
	const FIntVector CellOffset(
		FMath::RoundToInt(OffsetInCells.X),
		FMath::RoundToInt(OffsetInCells.Y),
		FMath::RoundToInt(OffsetInCells.Z));

	NiagaraWindGridSimulation->SetVariableInt(NameGridMotionOffsetIndexX, CellOffset.X);
	NiagaraWindGridSimulation->SetVariableInt(NameGridMotionOffsetIndexY, CellOffset.Y);
	NiagaraWindGridSimulation->SetVariableInt(NameGridMotionOffsetIndexZ, CellOffset.Z);

	NiagaraWindGridSimulation->SetWorldLocation(GridSnappedWorldLocation);
}

void UDynamicWindGridSimulation::TryInitialize()
{
	if (bInitialized)
	{
		return;
	}

	const UDynamicWindSettings* Settings = GetDefault<UDynamicWindSettings>();

	if (Settings->WindGridNiagaraSystem.IsNull())
	{
		// Nothing configured, which is the default for projects not using the grid. Stop retrying
		// rather than churning every frame.
		bInitialized = true;
		return;
	}

	if (!WeakPlayerController.IsValid() || !WeakWorld.IsValid())
	{
		return;
	}

	if (!bAssetLoadRequested)
	{
		bAssetLoadRequested = true;

		TArray<FSoftObjectPath> ObjectsToLoad;
		ObjectsToLoad.Add(Settings->WindGridNiagaraSystem.ToSoftObjectPath());
		if (!Settings->WindInjectionNDC.IsNull())
		{
			ObjectsToLoad.Add(Settings->WindInjectionNDC.ToSoftObjectPath());
		}

		// Re-entered from the completion delegate rather than polled, matching shallow water. The
		// streamable handle is dropped once loading finishes, so the hard references have to be taken on
		// the way back in, before a collection can run.
		UAssetManager::GetStreamableManager().RequestAsyncLoad(ObjectsToLoad,
			FStreamableDelegate::CreateWeakLambda(this, [this]()
				{
					bAssetLoadCompleted = true;
					TryInitialize();
				})
		);

		return;
	}

	if (!bAssetLoadCompleted)
	{
		return;
	}

	// Taken before anything below can return early: until these hard references exist nothing keeps the
	// assets resident, and a collection would make the next entry report a load failure that never was.
	UNiagaraSystem* GridTemplate = Settings->WindGridNiagaraSystem.Get();
	WindInjectionNDC = Settings->WindInjectionNDC.Get();

	if (GridTemplate == nullptr)
	{
		UE_LOGF(LogDynamicWind, Warning, "Wind grid Niagara system failed to load; the grid will not run this session");
		bInitialized = true;
		return;
	}

	LoadedGridTemplate = GridTemplate;

	FVector TrackedLocation = FVector::ZeroVector;
	if (!TryGetTrackedLocation(TrackedLocation))
	{
		return;
	}

	// Spawn on the grid: the first tick derives its cell offset from wherever the component sits, so an
	// unsnapped spawn reads as a spurious one-cell scroll.
	const double WorldCellSize = Settings->OutputVolume.GetCellSize();
	const FVector SpawnLocation = TrackedLocation.GridSnap(WorldCellSize);

	CreateVolumeRTs();

	NiagaraWindGridSimulation = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
		WeakWorld.Get(), GridTemplate, SpawnLocation, FRotator::ZeroRotator, FVector::OneVector,
		/*bAutoDestroy*/ false, /*bAutoActivate*/ false, ENCPoolMethod::None, /*bPreCullCheck*/ false);

	if (NiagaraWindGridSimulation == nullptr)
	{
		UE_LOGF(LogDynamicWind, Warning, "Wind grid Niagara system failed to spawn");
		bInitialized = true;
		return;
	}
	
	NiagaraWindGridSimulation->SetUsingAbsoluteRotation(true);

	InitializeSimParameters();
	NiagaraWindGridSimulation->Activate();

	// Flush deliberately not armed here: this runs from a delegate, so Tick may follow in the same frame.
	// Tick's own transition detection covers this activation and defers a full tick.
	bInitialized = true;

	UE_LOGF(LogDynamicWind, Log, "Wind grid initialized at %ls", *SpawnLocation.ToCompactString());
}

void UDynamicWindGridSimulation::CreateVolumeRTs()
{
	// Niagara's render target volume DI owns the dimensions, format, clear colour and UAV flag, and re-initializes the 
	// target when they do not match. Sizing it here would be overwritten on the first tick.
	OutputVolumeRT = NewObject<UTextureRenderTargetVolume>(this);
	check(OutputVolumeRT);

	InputVolumeRT = NewObject<UTextureRenderTargetVolume>(this);
	check(InputVolumeRT);
}

void UDynamicWindGridSimulation::InitializeSimParameters()
{
	if (NiagaraWindGridSimulation == nullptr)
	{
		return;
	}

	const UDynamicWindSettings* Settings = GetDefault<UDynamicWindSettings>();

	// Max-axis scalar, matching shallow water. The simulation derives its own cubic per-axis grid.
	NiagaraWindGridSimulation->SetVariableInt(NameResolutionMaxAxis, Settings->OutputVolume.ResolutionMaxAxis);
	NiagaraWindGridSimulation->SetVariableVec3(NameWorldGridSize, Settings->OutputVolume.WorldSize);
	NiagaraWindGridSimulation->SetVariableTextureRenderTarget(NameOutputVolumeRT, OutputVolumeRT);
	NiagaraWindGridSimulation->SetVariableTextureRenderTarget(NameInputVolumeRT, InputVolumeRT);

	// Applies wind set before the simulation existed, which is the normal case.
	ApplyGlobalWindToSim();
}

bool UDynamicWindGridSimulation::TryGetPublishedTransforms(FTransform& OutUVToWorld, FTransform& OutWorldToUV) const
{
	if (NiagaraWindGridSimulation == nullptr || !NiagaraWindGridSimulation->IsActive())
	{
		return false;
	}

	// LWC rebase on: the matrices are UV to absolute world, which is what the external-volume API expects.
	const TArray<FMatrix> SimTransforms = UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayMatrix(
		NiagaraWindGridSimulation, NameGridTransform, /*bApplyLWCRebase*/ true);

	if (SimTransforms.Num() <= GridTransformWorldToUVIndex)
	{
		// The simulation has not written its transforms yet.
		return false;
	}

	const FTransform UVToWorld(SimTransforms[GridTransformUVToWorldIndex]);

	// A degenerate axis makes the transform singular, and the provider inverts it.
	if (UVToWorld.GetScale3D().GetMin() <= 0.0)
	{
		return false;
	}

	OutUVToWorld = UVToWorld;
	OutWorldToUV = FTransform(SimTransforms[GridTransformWorldToUVIndex]);

	return true;
}

bool UDynamicWindGridSimulation::TryGetVelocityTexture(
	UTextureRenderTargetVolume*& OutVelocityTexture, FTransform& OutUVToWorld, FTransform& OutWorldToUV) const
{
	if (OutputVolumeRT == nullptr || !TryGetPublishedTransforms(OutUVToWorld, OutWorldToUV))
	{
		return false;
	}

	OutVelocityTexture = OutputVolumeRT;

	return true;
}

void UDynamicWindGridSimulation::UpdateVolumeFromSimTransform()
{
	if (OutputVolumeRT == nullptr || WindSubsystem == nullptr)
	{
		return;
	}

	FTransform UVToWorld;
	FTransform WorldToUV;
	if (!TryGetPublishedTransforms(UVToWorld, WorldToUV))
	{
		return;
	}

	FDynamicWindSimulationVolumeParameters Params;

	Params.VolumeTexture = OutputVolumeRT;
	Params.VolumeUVToWorld = UVToWorld;
	Params.VelocityToMeters = DynamicWindGridVelocityToMeters;

	if (VolumeHandle.IsValid())
	{
		WindSubsystem->UpdateExternalVolume(VolumeHandle, Params);
	}
	else
	{
		// Waits for the first published transform: a guessed one would describe a different region than
		// the texels the simulation produced.
		VolumeHandle = WindSubsystem->RegisterExternalVolume(Params, this);
	}
}

void UDynamicWindGridSimulation::ReleaseVolumeIfSimulationInactive()
{
	if (!VolumeHandle.IsValid() || WindSubsystem == nullptr)
	{
		return;
	}

	if (NiagaraWindGridSimulation != nullptr && NiagaraWindGridSimulation->IsActive())
	{
		return;
	}

	// The array keeps its last value after the simulation stops, so an inactive component is the only
	// staleness signal. Left registered it contributes wind at an abandoned origin.
	WindSubsystem->ReleaseExternalVolume(VolumeHandle);
	VolumeHandle = FDynamicWindSimulationVolumeHandle();

	UE_LOGF(LogDynamicWind, Verbose, "Wind grid simulation went inactive; released the external volume");
}

//
// Player tracking
//

APawn* UDynamicWindGridSimulation::GetNonSpectatorPawnFromWeakController() const
{
	if (const APlayerController* Controller = WeakPlayerController.Get())
	{
		APawn* Pawn = Controller->GetPawn();
		if (Pawn != nullptr && !Pawn->GetClass()->IsChildOf(ASpectatorPawn::StaticClass()))
		{
			return Pawn;
		}
	}
	return nullptr;
}

bool UDynamicWindGridSimulation::TryGetCameraLocation(FVector& OutLocation) const
{
	if (const APlayerController* Controller = WeakPlayerController.Get())
	{
		if (const APlayerCameraManager* CameraManager = Controller->PlayerCameraManager)
		{
			OutLocation = CameraManager->GetCameraLocation();
			return true;
		}
	}
	return false;
}

APawn* UDynamicWindGridSimulation::GetTheMostRelevantPlayerPawn() const
{
	if (APawn* Pawn = GetNonSpectatorPawnFromWeakController())
	{
		return Pawn;
	}

	// Spectating and replays have no possessed pawn, so follow what the controller is watching. The view
	// target is the answer by definition, and O(1) - the old nearest-pawn search approximated it by
	// scanning every pawn every frame.
	if (const APlayerController* Controller = WeakPlayerController.Get())
	{
		APawn* ViewTargetPawn = Cast<APawn>(Controller->GetViewTarget());
		if (ViewTargetPawn != nullptr && !ViewTargetPawn->IsA<ASpectatorPawn>())
		{
			return ViewTargetPawn;
		}
	}

	return nullptr;
}

bool UDynamicWindGridSimulation::TryGetTrackedLocation(FVector& OutLocation) const
{
	if (const APawn* Pawn = GetTheMostRelevantPlayerPawn())
	{
		// Anchor at the pawn's feet rather than its capsule centre, which sits mid-torso. This still
		// lifts with a jumping pawn, accepted for now, but it drops the half-height bias and holds
		// steady through a crouch, where the capsule shrinks about a maintained base location.
		OutLocation = Pawn->GetActorLocation();
		OutLocation.Z -= Pawn->GetSimpleCollisionHalfHeight();
		return true;
	}

	// No pawn anywhere still leaves a viewpoint worth simulating around.
	return TryGetCameraLocation(OutLocation);
}

//
// Velocity injection
//

void UDynamicWindGridSimulation::InjectSingleFrameVelocity(
	const FVector& Position, const FVector& Velocity, float Divergence, float Radius)
{
	// Tested against the setting, not the loaded asset, which is null until the async load
	// finishes, so guarding on it would drop everything arriving in the startup window the queue exists
	// to cover. The setting answers "will there ever be a channel" immediately.
	if (GetDefault<UDynamicWindSettings>()->WindInjectionNDC.IsNull())
	{
		return;
	}

	// Queue anything arriving before the simulation runs, so velocities added at level start still land.
	if (NiagaraWindGridSimulation == nullptr || !NiagaraWindGridSimulation->IsActive())
	{
		const int32 MaxPending = FMath::Max(0, CVarDynamicWindGridMaxPendingVelocities.GetValueOnGameThread());
		if (MaxPending == 0)
		{
			return;
		}

		if (PendingVelocities.Num() >= MaxPending)
		{
			PendingVelocities.RemoveAt(0, PendingVelocities.Num() - MaxPending + 1, EAllowShrinking::No);
		}

		FPendingVelocity& Pending = PendingVelocities.AddDefaulted_GetRef();
		Pending.Position = Position;
		Pending.Velocity = Velocity;
		Pending.Divergence = Divergence;
		Pending.Radius = Radius;
		return;
	}

	WriteVelocityToNDC(Position, Velocity, Divergence, Radius);
}

void UDynamicWindGridSimulation::FlushPendingVelocities()
{
	for (const FPendingVelocity& Pending : PendingVelocities)
	{
		WriteVelocityToNDC(Pending.Position, Pending.Velocity, Pending.Divergence, Pending.Radius);
	}

	PendingVelocities.Reset();
}

void UDynamicWindGridSimulation::WriteVelocityToNDC(
	const FVector& Position, const FVector& Velocity, float Divergence, float Radius) const
{
	if (WindInjectionNDC == nullptr || NiagaraWindGridSimulation == nullptr)
	{
		return;
	}

	// Only GPU visibility is needed: the simulation reads this channel, nothing on the game or CPU side
	// observes it, and each extra visibility costs a staging copy.
	UNiagaraDataChannelWriter* Writer = UNiagaraDataChannelLibrary::WriteToNiagaraDataChannel(
		NiagaraWindGridSimulation, WindInjectionNDC, FNiagaraDataChannelSearchParameters(Position), /*Count*/ 1,
		/*bVisibleToGame*/ false, /*bVisibleToCPU*/ false, /*bVisibleToGPU*/ true,
		TEXT("DynamicWindSingleFrameVelocity"));

	if (Writer == nullptr)
	{
		return;
	}

	constexpr int32 Index = 0;
	Writer->WritePosition(NamePosition, Index, Position);
	Writer->WriteVector(NameVelocity, Index, Velocity);
	Writer->WriteFloat(NameDivergence, Index, Divergence);
	Writer->WriteFloat(NameRadius, Index, Radius);
}

void UDynamicWindGridSimulation::Shutdown()
{
	// Both bindings outlive this object, and TryInitialize resets below to a state that would happily
	// spawn a second simulation. A controller-changed callback arriving after teardown would then leave
	// an orphan component that nothing owns: the subsystem has already dropped its reference to this
	// grid, so Shutdown will not run again to clean it up.
	if (ULocalPlayer* LocalPlayer = WeakLocalPlayer.Get())
	{
		LocalPlayer->OnPlayerControllerChanged().RemoveAll(this);
	}
	WeakLocalPlayer.Reset();

	if (UGameInstance* GameInstance = WeakGameInstance.Get())
	{
		GameInstance->OnLocalPlayerAddedEvent.RemoveAll(this);
		GameInstance->OnLocalPlayerRemovedEvent.RemoveAll(this);
	}
	WeakGameInstance.Reset();

	if (APlayerController* Controller = WeakPlayerController.Get())
	{
		Controller->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnLocalPlayerPawnBecomesValid);
	}
	WeakPlayerController.Reset();
	WeakWorld.Reset();

	if (VolumeHandle.IsValid() && WindSubsystem != nullptr)
	{
		WindSubsystem->ReleaseExternalVolume(VolumeHandle);
	}
	VolumeHandle = FDynamicWindSimulationVolumeHandle();

	if (NiagaraWindGridSimulation != nullptr)
	{
		NiagaraWindGridSimulation->DestroyComponent();
		NiagaraWindGridSimulation = nullptr;
	}

	OutputVolumeRT = nullptr;
	InputVolumeRT = nullptr;
	WindInjectionNDC = nullptr;
	LoadedGridTemplate = nullptr;
	WindSubsystem = nullptr;
	PendingVelocities.Reset();

	bInitialized = false;
	bAssetLoadRequested = false;
	bAssetLoadCompleted = false;
	bWasSimulationActive = false;
	bFlushPendingVelocitiesNextTick = false;
}
