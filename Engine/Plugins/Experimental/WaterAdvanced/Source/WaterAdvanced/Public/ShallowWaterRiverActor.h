// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"
#include "BakedShallowWaterSimulationComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Chaos/HeightField.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "ShallowWaterRiverActor.generated.h"

#define UE_API WATERADVANCED_API

class UNiagaraComponent;
class UNiagaraSystem;
class AWaterBody;
class AWaterZone;
class ALandscape;
class UBodySetup;

UENUM(BlueprintType)
enum EShallowWaterRenderState : int
{
	WaterComponent,
	WaterComponentWithBakedSim,
	LiveSim,
	BakedSim,
	DebugRenderBottomContour,
	DebugRenderFoam,
};


UCLASS(MinimalAPI, BlueprintType, HideCategories = (Physics, Replication, Input, Collision))
class UShallowWaterRiverComponent : public UPrimitiveComponent
{
	GENERATED_UCLASS_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Niagara River Simulation"))
	TObjectPtr <class UNiagaraSystem> NiagaraRiverSimulation;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Resolution Max Axis"))
	int ResolutionMaxAxis;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Source Width"))
	float SourceSize;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Speed"))
	float SimSpeed = 10.f;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Num Substeps"))
	int NumSteps = 10;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Match Spline"))
	bool bMatchSpline = true;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Match Spline Height Amount", EditCondition = "bMatchSpline"))
	float MatchSplineHeightAmount = 2.;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Remove Outside Spline Amount", EditCondition = "bMatchSpline"))
	float RemoveOutsideSplineAmount = 50.;

	UPROPERTY(EditAnywhere, Category = "Simulation")
	bool bDisableCPUThrottling = true;

	UPROPERTY(EditAnywhere, Category = "Water", meta = (DisplayName = "Source River Water Bodies"))
	TArray<TSoftObjectPtr<AWaterBody>> SourceRiverWaterBodies;

	UPROPERTY(EditAnywhere, Category = "Water", meta = (DisplayName = "Sink River Water Bodies"))
	TArray<TSoftObjectPtr<AWaterBody>> SinkRiverWaterBodies;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Render State"))
	TEnumAsByte<EShallowWaterRenderState> RenderState = EShallowWaterRenderState::WaterComponent;
	
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Baked Sim Material"))
	TObjectPtr <class UMaterialInstance> BakedSimMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Baked UnderWater Sim Material"))
	TObjectPtr <class UMaterialInstance> BakedSimUnderWaterMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Baked Sim River To Lake Transition Material"))
	TObjectPtr <class UMaterialInstance> BakedSimRiverToLakeTransitionMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Baked Sim River To Ocean Transition Material"))
	TObjectPtr <class UMaterialInstance> BakedSimRiverToOceanTransitionMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Spline River Material"))
	TObjectPtr <class UMaterialInstance> SplineRiverMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Spline River To Lake Transition Material"))
	TObjectPtr <class UMaterialInstance> SplineRiverToLakeTransitionMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Spline River To Ocean Transition Material"))
	TObjectPtr <class UMaterialInstance> SplineRiverToOceanTransitionMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Spline River UnderWater Material"))
	TObjectPtr <class UMaterialInstance> SplineRiverUnderWaterMaterial;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Smoothing Width"))
	int SmoothingWidth = 5;

	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Smoothing Cutoff"))
	float SmoothingCutoff = 500.f;

	UPROPERTY()
	bool bUseVirtualTextures = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Rendering")
	bool bUseNormalMapVirtualTexture = true;

	UPROPERTY()
	FVector2D SimRes;

	UPROPERTY()
	float  SimDx;
	
	UPROPERTY()
	TObjectPtr<UTexture2D> BakedWaterSurfaceTexture;
	
	UPROPERTY()
	TObjectPtr<UTexture2D> BakedFoamTexture;

	UPROPERTY()
	TObjectPtr<UTexture2D> BakedWaterSurfaceNormalTexture;

	//UPROPERTY(EditAnywhere, Category = "Shallow Water")
	//TObjectPtr<UTexture2D> SignedDistanceToSplineTexture;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	bool bUseCapture = true;

	/** When true, scene captures only run on initialization/reset instead of every frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	bool bCaptureOnlyOnReset = false;

	/** When true, the actor list is treated as an exclusion list (capture full scene minus listed actors) instead of a ShowOnly list. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	bool bBottomContourExclusionMode = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	bool bRecursivelyAddAttachedActors = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	TArray<TSoftObjectPtr<AActor>> BottomContourLandscapeActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (EditCondition = "!bBottomContourExclusionMode"))
	TArray<TSoftObjectPtr<AActor>> BottomContourActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (EditCondition = "!bBottomContourExclusionMode"))
	TArray<FName> BottomContourTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	float BottomContourCaptureOffset = 15000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (DisplayName = "Scene Capture LOD Distance Factor"))
	float SceneCaptureLODDistanceFactor = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	TArray<TSoftObjectPtr<AActor>> DilatedBottomContourActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	TArray<FName> DilatedBottomContourTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	float BottomContourCollisionDilation = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (DisplayName = "Excluded Capture Actors", EditCondition = "bBottomContourExclusionMode"))
	TArray<TSoftObjectPtr<AActor>> ExcludedCaptureActors;
#endif // WITH_EDITORONLY_DATA

	/** When true, baking produces a heightfield collision surface instead of per-segment convex hulls. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Heightfield Collisions")
	bool bUseHeightfieldCollision = true;

	/** Resolution multiplier for heightfield collision (0-1). Lower values reduce detail but improve performance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Heightfield Collisions", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float HeightfieldCollisionResolution = 0.5f;

	UE_API virtual void PostLoad() override;

	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UE_API virtual void OnUnregister() override;

	UE_API void UpdateRenderState();

	UE_API void SetWaterMIDParameters(UMaterialInstanceDynamic* WaterMID);

#if WITH_EDITOR
	/** Build (or rebuild) the cached heightfield geometry from the baked sim and create the physics actor. */
	UE_API void BuildCollision();

	/** Expand convex collision on water body spline meshes to match the baked water surface height. */
	UE_API void ExpandConvexCollisionToWaterSurface();

	UE_API void Rebuild();

	UE_API void AddActorsToRawArray(const TArray<TSoftObjectPtr<AActor>>& ActorsArray, TArray<AActor*>& BottomContourActorsRawPtr);

	UE_API void AddTaggedActorsToArray(TArray<FName>& TagsToUse, TArray<AActor*>& BottomContourActorsRawPtr);

	UE_API void Bake();

	UE_API void InitializeVirtualTexture(TObjectPtr<UTexture2D> InTexture);	

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	UFUNCTION()
	UE_API void OnWaterInfoTextureArrayCreated(const UTextureRenderTarget2DArray* InWaterInfoTexture);

	bool ShouldDisableCPUThrottling() { return true; }
#endif // WITH_EDITOR

	UFUNCTION(BlueprintCallable, Category = "Shallow Water River")
	UE_API void SetPaused(bool Pause);

protected:
	// Asset can be set in Project Settings - Plugins - Water ShallowWaterSimulation
	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UNiagaraComponent> RiverSimSystem;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<const UTextureRenderTarget2DArray> WaterInfoTexture;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedWaterSurfaceRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedFoamRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedWaterSurfaceNormalRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UBakedShallowWaterSimulationComponent> BakedSim;

	UE_API bool QueryWaterAtSplinePoint(TSoftObjectPtr<AWaterBody> WaterBody, int SplinePoint, FVector& OutPos, FVector& OutTangent, float& OutWidth, float& OutDepth);
	UE_API void ConvertToVirtualTextures();

private:
	bool bIsInitialized;	
	bool bTickInitialize;
	bool bRenderStateTickInitialize;
	bool bCollisionBuiltThisSession;

	UPROPERTY()
	TSet <TSoftObjectPtr<AWaterBody>> AllWaterBodies;

	UPROPERTY()
	FVector2D WorldGridSize;

	UPROPERTY()
	FVector SystemPos;
	
	UPROPERTY()
	TObjectPtr<UTextureRenderTarget2D> NormalDetailRT;

	UPROPERTY()
	TObjectPtr<class UNiagaraSystem> OceanPatchSystem;

	/** Cached heightfield geometry, built once after baking. */
	Chaos::FHeightFieldPtr CachedHeightField;
	FVector CachedHeightFieldOrigin = FVector::ZeroVector;

	/** Heightfield physics actor - owned by this component, wired to resolve
	 *  as the first source water body for traces/overlaps. */
	FPhysicsActorHandle HeightfieldPhysicsActor;

	UPROPERTY(Transient)
	TObjectPtr<UBodySetup> HeightfieldBodySetup;

	FBodyInstance HeightfieldBodyInstance;
	bool bHeightfieldPhysicsActive = false;

	/** Build CachedHeightField geometry from BakedSim data at the given resolution multiplier. */
	void BuildHeightfieldGeometry(float ResolutionMultiplier);

	/** Create the Chaos heightfield physics actor from CachedHeightField.
	 *  Rebuilds geometry from BakedSim if not already cached.
	 *  Wires BodyInstance.OwnerComponent to the first water body's river component
	 *  so traces resolve to AWaterBody. */
	void CreateHeightfieldPhysicsActor();

	/** Destroy the heightfield physics actor and clean up. */
	void DestroyHeightfieldPhysicsActor();

	FDelegateHandle ShouldDisableCPUThrottlingDelegateHandle;

	// Find/create the level set renderer singleton actor as required. Return whether the found or created actor.
	TObjectPtr<UTextureRenderTarget2D> GetSharedFFTOceanPatchNormalRTFromSubsystem(UWorld* World);

#if WITH_EDITOR
	FBoxSphereBounds InitializeCaptureDI(const FName &DIName, TArray<AActor*> RawActorPtrArray, bool bExclusionMode = false);
#endif // WITH_EDITOR
	
	
};

UCLASS(MinimalAPI, BlueprintType, HideCategories = (Physics, Replication, Input, Collision))
class AShallowWaterRiver : public AActor
{
	GENERATED_UCLASS_BODY()

private:
	// Asset can be set in Project Settings - Plugins - Water ShallowWaterSimulation
	UPROPERTY(VisibleAnywhere, Category = "Shallow Water")
	TObjectPtr<UShallowWaterRiverComponent> ShallowWaterRiverComponent;
};

#undef UE_API
