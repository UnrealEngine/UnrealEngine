// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"
#include "BakedShallowWaterSimulationComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Math/Float16.h"
#include "Math/Float16Color.h"
#include "Chaos/HeightField.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "Templates/SharedPointer.h"
#include "ShallowWaterRiverActor.generated.h"

#define UE_API WATERADVANCED_API

class UNiagaraComponent;
class UNiagaraSystem;
class AWaterBody;
class AWaterZone;
class ALandscape;
class UBodySetup;
class UWaterBodyComponent;
class UMaterialInterface;
class FShallowWaterConvergenceMonitor;

UENUM(BlueprintType)
enum EShallowWaterRenderState : int
{
	WaterComponent,
	WaterComponentWithBakedSim,
	LiveSim,
	BakedSim,
	DebugRenderBottomContour,
	DebugRenderFoam,
	// Appended, not inserted: this enum is serialized by value as a TEnumAsByte UPROPERTY in level
	// packages, so reordering would repoint every existing river's Render State.
	WaterComponentWithLiveSim,
	/** As WaterComponentWithBakedSim, plus the baked flow drawn as velocity arrows on the water surface. */
	BakedSimWithVelocityVectors,
};

UENUM(BlueprintType)
enum class EWaterInputPaintChannel : uint8
{
	/** SimPaintRT.R - scales local flow magnitude */
	Acceleration,
	/** SimPaintRT.G - damps fast areas */
	Drag,
	/** SimPaintRT.B - spline-match weight */
	SplineMatch,
	/** MaterialPaintRT.R - render-time normal blend mask */
	NormalMask,
	/** MaterialPaintRT.G - render-time foam mask */
	Foam,
	/** MaterialPaintRT.B - render-time custom mask (project-defined) */
	Custom,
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

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Speed", ClampMin = "0.01"))
	float SimSpeed = 10.f;

	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (DisplayName = "Num Substeps", ClampMin = "1"))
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

	/** Which live render state the Reset button lands in: Water Component With Live Sim when set, so the running
	 *  simulation draws through the water body mesh, or Live Sim when clear, so it draws through the Niagara
	 *  surface. Only affects Reset - the Render State dropdown can still select either directly. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Rendering", meta = (DisplayName = "Reset Uses Waterbody Rendering"))
	bool bResetUsesWaterbodyRendering = false;

#if WITH_EDITORONLY_DATA
	/** Draw every velocity vector at the same length, so only the flow direction shows. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Normalize Velocity Vectors", EditCondition = "RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors", EditConditionHides))
	bool bNormalizeVelocityVectors = false;

	/** Velocity vector length scale. At 1, a vector is its world-space velocity (cm/s drawn as cm, the distance the
	 *  water covers in one second); a normalized vector spans the spacing between neighboring vectors. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Velocity Vector Length Multiplier", EditCondition = "RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors", EditConditionHides, ClampMin = "0.01", ClampMax = "10.0", UIMin = "0.1", UIMax = "4.0"))
	float VelocityVectorLengthMultiplier = 1.f;

	/** Sim cells between neighboring velocity vectors along each axis. Low values draw many vectors and cost more. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Velocity Vector Stride", EditCondition = "RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors", EditConditionHides, ClampMin = "1", UIMin = "1", UIMax = "64"))
	int32 VelocityVectorStride = 16;

	/** Cells shallower than this are treated as dry and get no velocity vector. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Velocity Vector Min Depth", EditCondition = "RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors", EditConditionHides, ClampMin = "0.0", Units = "cm"))
	float VelocityVectorMinDepth = 1.f;

	/** Color of the velocity vectors, drawn as unlit screen-space lines. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Velocity Vector Color", EditCondition = "RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors", EditConditionHides))
	FLinearColor VelocityVectorColor = FLinearColor(1.f, 0.85f, 0.f);
#endif // WITH_EDITORONLY_DATA
	
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Baked Sim Material"))
	TObjectPtr <class UMaterialInstance> BakedSimMaterial;

#if WITH_EDITORONLY_DATA
	/** Water body material for WaterComponentWithLiveSim. Shares the Baked Sim Material's parent but sets
	 *  MF_ShallowWaterRiver's "LiveSim" static switch, so it decodes the running simulation's render targets
	 *  instead of the baked textures.
	 *
	 *  Editor-only data: the render targets it samples are created solely by Rebuild(), which is WITH_EDITOR, so
	 *  no cooked render state can select it. Serializing it normally would harvest the material into cooked
	 *  packages that can never use it. */
	UPROPERTY(EditAnywhere, Category = "Rendering", meta = (DisplayName = "Live Sim Material"))
	TObjectPtr <class UMaterialInstance> LiveSimMaterial;
#endif // WITH_EDITORONLY_DATA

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

	/** When true, bake a water-surface normal texture and route it through the VT or non-VT path (per
	 *  bUseVirtualTextures). When false, no normal texture is written out and normals are computed at render time.
	 *  (Property kept as bUseNormalMapVirtualTexture for serialization back-compat; editor label is "Use Normal Map Texture".) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Rendering", meta = (DisplayName = "Use Normal Map Texture"))
	bool bUseNormalMapVirtualTexture = true;

	UPROPERTY()
	FVector2D SimRes;

	UPROPERTY()
	float  SimDx;
	
	/** Water surface height, R16F full precision. Sampled alongside the packed texture below. */
	UPROPERTY()
	TObjectPtr<UTexture2D> BakedWaterHeightTexture;

	/** Packed sim data, uncompressed RGBA8: R=depth (normalized by BakedDepthMax), G=velX, B=velY (biased by
	 *  BakedVelocityMaxSpeed), A=foam. Not block compressed: BC7 shares one index palette per block across RGB,
	 *  which terraced the uncorrelated depth and velocity channels. */
	UPROPERTY()
	TObjectPtr<UTexture2D> BakedWaterSurfaceTexture;

	UPROPERTY()
	TObjectPtr<UTexture2D> BakedWaterSurfaceNormalTexture;

	/** DEPRECATED: legacy separate foam texture. Foam now rides in BakedWaterSurfaceTexture's alpha; this is
	 *  retained (same name, no redirect) only so legacy bakes still deserialize and can be migrated to the packed
	 *  layout - it is read once during migration and then cleared. */
	UPROPERTY(meta = (DeprecatedProperty))
	TObjectPtr<UTexture2D> BakedFoamTexture;

	/** Ceiling on BakedDepthMax, in cm. The deepest texel sets the 8-bit quantization step (~BakedDepthMax/255) for
	 *  the whole river, so one deep hole would terrace the shoreline. Depth past this saturates, as it already does
	 *  visually (absorption bottoms out well before it). */
	UPROPERTY(EditAnywhere, Category = "Shallow Water", meta = (DisplayName = "Max Encoded Depth", ClampMin = "1.0", Units = "cm"))
	float MaxEncodedDepth = 5000.f;

	/** Ceiling on BakedVelocityMaxSpeed, in cm/s. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water", meta = (DisplayName = "Max Encoded Speed", ClampMin = "1.0", Units = "cm/s"))
	float MaxEncodedSpeed = 2000.f;

	/** Percentile of the wet-texel depth distribution setting BakedDepthMax, before Max Encoded Depth caps it. 1.0
	 *  uses the deepest texel; lower lets outlier holes saturate instead of coarsening the step everywhere. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Shallow Water", meta = (DisplayName = "Depth Encode Percentile", ClampMin = "0.5", ClampMax = "1.0"))
	float DepthEncodePercentile = 0.99f;

	/** As Depth Encode Percentile, for BakedVelocityMaxSpeed: lowering it clips the fastest water to buy velocity
	 *  precision across the rest of the river. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Shallow Water", meta = (DisplayName = "Velocity Encode Percentile", ClampMin = "0.5", ClampMax = "1.0"))
	float VelocityEncodePercentile = 0.99f;

#if WITH_EDITORONLY_DATA
	/** How far, in cm, foam extrapolates outward, for both the simulated and the painted foam. Peaks are kept as-is;
	 *  around them foam falls off smoothly (Gaussian shoulder) to ~0 at this distance, so the material's coverage
	 *  erosion gets a long, soft ramp instead of a hard 0/1 boundary. Editing it re-applies the falloff to the
	 *  current bake from the stored unextrapolated foam, without re-simulating. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water", meta = (DisplayName = "Foam Falloff Distance", ClampMin = "0.0", UIMax = "3000.0", Units = "cm"))
	float FoamFalloffDistance = 0.f;

	/** Unextrapolated simulated foam (R16F) captured at bake; FoamFalloffDistance is re-applied from it. Never
	 *  rendered. */
	UPROPERTY()
	TObjectPtr<UTexture2D> BakedFoamSourceTexture;

	/** The FoamFalloffDistance the packed texture's foam alpha currently carries; 0 means the alpha is still raw. */
	UPROPERTY()
	float BakedFoamFalloffDistance = 0.f;
#endif // WITH_EDITORONLY_DATA

	/** Depth normalization scalar for the packed texture's R channel (world depth = R * BakedDepthMax). Computed per
	 *  bake from DepthEncodePercentile, clamped to MaxEncodedDepth. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Shallow Water")
	float BakedDepthMax = 0.f;

	/** Velocity de-bias scalar for the packed texture's G/B channels (velXY = (GB - 0.5) * 2 * BakedVelocityMaxSpeed).
	 *  Computed per bake from VelocityEncodePercentile, clamped to MaxEncodedSpeed. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Shallow Water")
	float BakedVelocityMaxSpeed = 0.f;

	// Convergence monitor (live sim only; measured on the GPU with a non-blocking readback)

	/** Watch the live sim and notify when it has settled to a steady state, so you know when it is ready to bake. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water|Convergence")
	bool bMonitorConvergence = true;

	/** Seconds (excluding paused time) between the snapshots compared. Longer intervals average out slow waves at the cost of latency. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water|Convergence", meta = (EditCondition = "bMonitorConvergence", ClampMin = "0.05", Units = "s"))
	float ConvergenceSampleInterval = 0.5f;

	/** Time scale of the convergence test: trends are fitted over up to six of these windows. Longer windows reject
	 *  slower drifts and slower sloshing, at the cost of reporting later. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water|Convergence", meta = (EditCondition = "bMonitorConvergence", ClampMin = "1.0", Units = "s"))
	float ConvergencePlateauWindow = 5.0f;

	/** Largest Convergence Change that still counts as converged (0.05 = 5% drift over the fitted history, beyond
	 *  what the series' own noise explains). Bulk-state drift counts five times over. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water|Convergence", meta = (EditCondition = "bMonitorConvergence", ClampMin = "0.001", ClampMax = "1.0"))
	float ConvergencePlateauTolerance = 0.05f;

	/** Consecutive samples the plateau test must pass before convergence is reported. */
	UPROPERTY(EditAnywhere, Category = "Shallow Water|Convergence", meta = (EditCondition = "bMonitorConvergence", ClampMin = "1"))
	int32 ConvergenceSamplesRequired = 4;

	/** Latest mean |delta velocity| per wet texel per second. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Shallow Water|Convergence", meta = (Units = "cm/s^2"))
	float ConvergenceVelocityResidual = 0.f;

	/** Latest mean |delta depth| per wet texel per second. In water several meters deep the grid's half-float
	 *  quantization dominates this value; the plateau test is unaffected. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Shallow Water|Convergence", meta = (Units = "cm/s"))
	float ConvergenceDepthResidual = 0.f;

	/** Largest drift over the fitted history beyond what each series' own noise explains, relative to the series level,
	 *  across the residuals and the (weighted) bulk state. Converged while this stays within the tolerance. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Shallow Water|Convergence", meta = (DisplayName = "Convergence Change"))
	float ConvergenceChange = 0.f;

	/** Seconds (excluding paused time) since the sim last (re)started. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Shallow Water|Convergence", meta = (Units = "s"))
	float ConvergenceElapsedTime = 0.f;

	/** Set once the plateau test has passed Convergence Samples Required times in a row; cleared when the sim is
	 *  rebuilt or the change stays above three times the tolerance for a whole window of samples. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Shallow Water|Convergence")
	bool bConverged = false;

	//UPROPERTY(EditAnywhere, Category = "Shallow Water")
	//TObjectPtr<UTexture2D> SignedDistanceToSplineTexture;

	// --- Input Painting (see ClaudeProjects/WaterInputPainting/SPEC.md) ---

	/** Resolution multiplier for the painted input textures, relative to the sim grid resolution. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Input Painting", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float InputPaintResolutionScale = 0.25f;

	/** Preview material bound to the water bodies while painting. Samples whichever canvas (SimPaintRT or
	 *  MaterialPaintRT) the active channel routes to via its PaintRT texture parameter, so one material
	 *  previews both the sim and material-mask channels. When left unset, a default is loaded transiently
	 *  (see DefaultPaintPreviewMaterial) without dirtying this serialized property. */
	UPROPERTY(EditAnywhere, Category = "Input Painting")
	TObjectPtr<UMaterialInterface> PaintPreviewMaterial;

	/** Object channel the paint brush line-traces against to find the water surface. Leave at the default
	 *  (ECC_WorldStatic) to auto-detect the water body's own object channel (e.g. FCC_Object_Water in
	 *  Fortnite); set explicitly only in projects that route water collision through a different channel. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Input Painting")
	TEnumAsByte<ECollisionChannel> InputPaintTraceChannel = ECC_WorldStatic;

	/** Runtime-resident: material paint masks sampled by the water material at render time
	 *  (R=normal blend, G=foam, B=custom). Streamed as a virtual texture when bUseVirtualTextures is enabled. */
	UPROPERTY()
	TObjectPtr<UTexture2D> MaterialPaintTexture;

#if WITH_EDITORONLY_DATA
	/** Editor-only baked sim input texture (R=acceleration, G=drag, B=spline match; alpha unused). Fed to the Niagara sim. */
	UPROPERTY()
	TObjectPtr<UTexture2D> SimPaintTexture;

	/** Editor-only unextrapolated, non-virtual-texture companion to MaterialPaintTexture, baked when that mask is a VT
	 *  (which cannot be Canvas-sampled) or carries the foam falloff (which would compound on every re-seed). Used to
	 *  re-seed MaterialPaintRT on paint re-entry, to source domain resamples, and to re-apply the falloff on Bake. */
	UPROPERTY()
	TObjectPtr<UTexture2D> MaterialPaintSeedTexture;

	/** Editor-only working canvas for the sim channels (RGBA16F). Transient: rebuilt when painting. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> SimPaintRT;

	/** Editor-only working canvas for the material masks (RGBA16F: R=normal blend, G=foam, B=custom). Transient: rebuilt when painting. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> MaterialPaintRT;

	/** Editor-only cached brush MID used to stamp into the paint canvases. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> InputPaintBrushMID;

	/** Transient fallback preview material, lazily loaded when PaintPreviewMaterial is unset. Kept separate
	 *  (and Transient) so defaulting the preview never writes into the serialized PaintPreviewMaterial and
	 *  dirties the user's level. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DefaultPaintPreviewMaterial;

	/** Per-water-body restore state while paint preview is active (not reflected; weak ptrs are GC-safe). */
	struct FWaterBodyPaintPreviewState
	{
		TWeakObjectPtr<UWaterBodyComponent> WaterBodyComp;
		TWeakObjectPtr<UMaterialInterface> PriorMaterial;
		bool bPriorVisible = true;
	};
	TArray<FWaterBodyPaintPreviewState> InputPaintPreviewStates;
	bool bInputPaintPreviewActive = false;
	EWaterInputPaintChannel InputPaintPreviewChannel = EWaterInputPaintChannel::Acceleration;
	/** Render state to restore on exiting paint preview (preview forces WaterComponent to show the swap). */
	TEnumAsByte<EShallowWaterRenderState> InputPaintPriorRenderState = EShallowWaterRenderState::WaterComponent;
#endif // WITH_EDITORONLY_DATA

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

	/** Landscapes captured for the bottom contour. Rebuild() accepts ALandscape and ALandscapeStreamingProxy only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (AllowedClasses = "/Script/Landscape.LandscapeProxy"))
	TArray<TSoftObjectPtr<AActor>> BottomContourLandscapeActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (EditCondition = "!bBottomContourExclusionMode"))
	TArray<TSoftObjectPtr<AActor>> BottomContourActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (EditCondition = "!bBottomContourExclusionMode"))
	TArray<FName> BottomContourTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions")
	float BottomContourCaptureOffset = 15000.f;

	/**
	 * Scales the distance used for LOD selection in the bottom contour depth captures.
	 * 0 forces the highest-detail LOD (the renderer clamps it to 0.01), so the baked heightfield
	 * matches the real collision geometry rather than a distance-reduced LOD of it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collisions", meta = (DisplayName = "Scene Capture LOD Distance Factor"))
	float SceneCaptureLODDistanceFactor = 0.0f;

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

#if WITH_EDITOR
	//~ Begin UPrimitiveComponent Interface
	UE_API virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	UE_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	UE_API virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	UE_API virtual FBox GetStreamingBounds() const override;
	//~ End UPrimitiveComponent Interface
#endif // WITH_EDITOR

	/** True for every render state that runs the simulation live, as opposed to reading a bake. The callers that
	 *  drive Rebuild() (PostLoad, TickComponent), Bake() and the secondary emitters all key off this rather than
	 *  a single state, so a new live state picks up that behaviour without hunting down each comparison. Note
	 *  Rebuild() itself does not test the render state - its callers decide when to run it. */
	bool IsLiveSimRenderState() const
	{
		return RenderState == EShallowWaterRenderState::LiveSim
			|| RenderState == EShallowWaterRenderState::WaterComponentWithLiveSim;
	}

	/** True for every render state that has the Niagara system read the bake (ReadCachedSim) instead of simulating,
	 *  including WaterComponent. */
	bool ShouldReadBakedSim() const
	{
		return RenderState == EShallowWaterRenderState::BakedSim
			|| RenderState == EShallowWaterRenderState::WaterComponentWithBakedSim
			|| RenderState == EShallowWaterRenderState::WaterComponent
			|| RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors;
	}

#if WITH_EDITOR
	/** True while the convergence monitor is running for this river: monitoring enabled, live sim, editor world
	 *  (not PIE). The details panel keys the Bake button color and the unconverged-bake prompt off this. */
	UE_API bool IsConvergenceMonitorActive() const;
#endif

	/** Binds the sim textures and decode scalars the water materials sample. When bLiveSim is set, the
	 *  running simulation's render targets are bound in place of the baked textures; the material selects
	 *  the matching decode through its "LiveSim" static switch. */
	UE_API void SetWaterMIDParameters(UMaterialInstanceDynamic* WaterMID, bool bLiveSim = false);

	/** Compute the world-aligned, top-down transform of the sim region (world origin, world XY size,
	 *  and grid resolution) directly from the source/sink water bodies, without spinning up Niagara.
	 *  Lets the input-painting tool size/align its canvas before any sim runs. Returns false when there
	 *  are no valid water bodies or the region is degenerate. Mirrors the bounds/resolution math in Rebuild(). */
	UE_API bool ComputeSimTransform(FVector& OutOrigin, FVector2D& OutWorldSize, FIntPoint& OutRes) const;

#if WITH_EDITOR
	/** Build (or rebuild) the cached heightfield geometry from the baked sim and create the physics actor. */
	UE_API void BuildCollision();

	/** Record on the baked sim whether our heightfield supersedes the water bodies' spline-mesh convex collision,
	 *  and make them re-evaluate. A no-op when already in that state, so it never dirties packages needlessly. */
	UE_API void SetHeightfieldCollisionActive(bool bActive);

	/** Expand convex collision on water body spline meshes to match the baked water surface height. */
	UE_API void ExpandConvexCollisionToWaterSurface();

	UE_API void Rebuild();

	/** Add InActor plus the actors carrying its geometry (level instance contents, child actors, and attached
	 *  actors when bRecursivelyAddAttachedActors is set) to a scene capture list. Recursive; dedupes via VisitedActors. */
	UE_API void CollectCaptureActors(AActor* InActor, TArray<AActor*>& OutActorsRawPtr, TSet<const AActor*>& VisitedActors);

	UE_API void AddActorsToRawArray(const TArray<TSoftObjectPtr<AActor>>& ActorsArray, TArray<AActor*>& BottomContourActorsRawPtr);

	UE_API void AddTaggedActorsToArray(TArray<FName>& TagsToUse, TArray<AActor*>& BottomContourActorsRawPtr);

	UE_API void Bake();

	// --- Input Painting (editor-only; see ClaudeProjects/WaterInputPainting/SPEC.md) ---

	/** Allocate (or resize) the working paint canvases from ComputeSimTransform()*InputPaintResolutionScale,
	 *  seeding them from the baked input textures when present. Returns false if the region is invalid. */
	UE_API bool EnsureInputPaintCanvases();

	/** Ensure the river has a surface the paint brush can line-trace against (the heightfield physics
	 *  actor when bUseHeightfieldCollision, otherwise the water bodies' spline-mesh convex collision).
	 *  Re-registering the component (Render State edits, PIE round-trips) tears the heightfield down
	 *  without rebuilding it, leaving paint mode with nothing to hit; call this when painting starts. */
	UE_API void EnsureInputPaintCollision();

	/** Stamp the brush into the canvas/channel routed by Channel, at top-down UV with per-axis UV radius.
	 *  FalloffExponent shapes the brush edge as weight = (1-dist)^Exponent: 1 = linear cone, higher = softer
	 *  peak, ->0 = hard disc (unbounded above). When bErase is true, the active channel is driven toward 0. */
	UE_API void StampInputPaint(EWaterInputPaintChannel Channel, const FVector2D& UV, const FVector2D& RadiusUV, float Strength, float FalloffExponent, bool bErase = false);

	/** Clear the canvas that owns Channel (the whole RGBA sim canvas, or the material canvas). */
	UE_API void ClearInputPaintCanvas(EWaterInputPaintChannel Channel);

	/** Bake the working canvases into SimPaintTexture (editor-only) and MaterialPaintTexture (runtime). */
	UE_API void BakeInputPaintTextures();

	/** True if HitActor is one of this river's source/sink water bodies (clamps painting to water). */
	UE_API bool IsPaintableWaterBody(const AActor* HitActor) const;

	/** Bind a preview material to the river's water bodies so painted strokes are visible live. */
	UE_API void BeginInputPaintPreview(EWaterInputPaintChannel Channel);

	/** Restore the water bodies' original materials/visibility after previewing. */
	UE_API void EndInputPaintPreview();

	/** Update the live preview to reflect the channel currently being painted (re-binds material if it crosses canvases). */
	UE_API void SetInputPaintPreviewChannel(EWaterInputPaintChannel Channel);

	UE_API void InitializeVirtualTexture(TObjectPtr<UTexture2D> InTexture);	

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	/** Strip editor/live-sim-only data (painted sim input, stale render-time-path normal) from cooked packages. */
	UE_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;

	UFUNCTION()
	UE_API void OnWaterInfoTextureArrayCreated(const UTextureRenderTarget2DArray* InWaterInfoTexture);

	bool ShouldDisableCPUThrottling() const { return bDisableCPUThrottling; }
#endif // WITH_EDITOR

	UFUNCTION(BlueprintCallable, Category = "Shallow Water River")
	UE_API void SetPaused(bool Pause);

	/**
	 * Returns the parameters needed to sample the baked water surface simulation texture.
	 * @param OutSystemPos					World-space reference point of the simulation grid (XY centre, Z bottom).
	 * @param OutWorldGridSize				World-space size of the simulation grid (X, Y).
	 * @param OutBakedWaterHeightTexture	R16F surface height texture.
	 * @param OutBakedWaterSurfaceTexture	Packed RGBA8 texture (R=depth, G=velX, B=velY, A=foam).
	 * @param OutDepthMax					Depth normalization scalar (world depth = R * OutDepthMax).
	 * @param OutVelocityMaxSpeed			Velocity de-bias scalar (velXY = (GB - 0.5) * 2 * OutVelocityMaxSpeed).
	 */
	UFUNCTION(BlueprintPure, Category = "Shallow Water River")
	UE_API void GetBakedWaterSimTextureSampleParameters(FVector& OutSystemPos, FVector2D& OutWorldGridSize, UTexture2D*& OutBakedWaterHeightTexture, UTexture2D*& OutBakedWaterSurfaceTexture, float& OutDepthMax, float& OutVelocityMaxSpeed) const;

	/**
	 * Sets the baked water surface sample parameters (location, size and texture) on the given material
	 * instance dynamic, using the same parameter names this component uses when driving its water materials.
	 * @param MID	The material instance dynamic to write the parameters into.
	 */
	UFUNCTION(BlueprintCallable, Category = "Shallow Water River")
	UE_API void SetBakedWaterSimTextureSampleParametersOnMID(UMaterialInstanceDynamic* MID) const;

protected:
	// Asset can be set in Project Settings - Plugins - Water ShallowWaterSimulation
	/** Live simulation built by Rebuild(). NonTransactional, like the render targets below, so an undo cannot hand
	 *  back a system a previous Rebuild() destroyed; see the teardown in Rebuild(). */
	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, NonTransactional, Category = "Shallow Water")
	TObjectPtr<UNiagaraComponent> RiverSimSystem;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<const UTextureRenderTarget2DArray> WaterInfoTexture;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, NonTransactional, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedWaterSurfaceRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, NonTransactional, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedFoamRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, NonTransactional, Category = "Shallow Water")
	TObjectPtr<UTextureRenderTarget2D> BakedWaterSurfaceNormalRT;

	UPROPERTY(BlueprintReadOnly, VisibleDefaultsOnly, Category = "Shallow Water")
	TObjectPtr<UBakedShallowWaterSimulationComponent> BakedSim;

#if WITH_EDITOR
	/** Feeds the convergence monitor one frame and mirrors its state into the Convergence properties. */
	void UpdateConvergenceMonitor(float DeltaTime);

	/** Forget all convergence state. Call whenever the sim restarts or its inputs change. */
	void ResetConvergenceMonitor();

	TSharedPtr<FShallowWaterConvergenceMonitor> ConvergenceMonitor;
#endif

	UE_API bool QueryWaterAtSplinePoint(TSoftObjectPtr<AWaterBody> WaterBody, int SplinePoint, FVector& OutPos, FVector& OutTangent, float& OutWidth, float& OutDepth);
	UE_API void ConvertToVirtualTextures();

private:
	bool bIsInitialized;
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

#if WITH_EDITOR
	/** Rebuilds the cached BakedSimWithVelocityVectors arrows from the CPU-side bake. Leaves the cache empty in every
	 *  other render state and without baked data. */
	void RebuildVelocityVectorLines();

	/** World-space line segments (vertex pairs) of the velocity vector arrows, shared read-only with the scene proxy. */
	TSharedPtr<const TArray<FVector>, ESPMode::ThreadSafe> VelocityVectorLineVertices;

	/** Bounds of VelocityVectorLineVertices; invalid when there are no arrows. */
	FBox VelocityVectorBounds = FBox(ForceInit);
#endif // WITH_EDITOR

	FDelegateHandle ShouldDisableCPUThrottlingDelegateHandle;

	// Get the normal RT from the FFT ocean subsystem
	TObjectPtr<UTextureRenderTarget2D> GetSharedFFTOceanPatchNormalRTFromSubsystem(UWorld* World);

#if WITH_EDITOR
	/** Configure one bottom-contour scene capture. Resolution is passed in rather than derived from
	 *  ResolutionMaxAxis so a capture with nothing to draw can be allocated at 1x1: it renders an empty depth
	 *  buffer, which is a uniform far-plane value that one texel represents exactly as well as millions. */
	FBoxSphereBounds InitializeCaptureDI(const FName& DIName, const TArray<AActor*>& RawActorPtrArray, FIntPoint Resolution, bool bExclusionMode = false);

	/** (Re)bind the preview material + params on the cached water bodies for the current preview channel. */
	void ApplyInputPaintPreview();

	/** RGBA selector for a paint channel (1 in the channel's canvas component, 0 elsewhere): sim Acceleration->R,
	 *  Drag->G, SplineMatch->B; material NormalMask->R, Foam->G, Custom->B. */
	static FLinearColor WaterInputPaintChannelMask(EWaterInputPaintChannel Channel);

	/** Read the single-channel R16F foam render target's red channel back to the CPU (for packing into the baked
	 *  texture's alpha). ReadFloat16Pixels only accepts PF_FloatRGBA, so a raw GPU readback is used. OutFoamValues
	 *  is always sized SizeX*SizeY when the dimensions are valid (zero-filled if the RT can't be read); returns
	 *  false if the dimensions are invalid or the render target resource is unavailable. */
	bool ReadFoamRenderTargetR16F(int32 SizeX, int32 SizeY, TArray<FFloat16>& OutFoamValues) const;

	/** Encode a dense sim grid (R=height, G=depth, B=velX, A=velY) + matching foam grid into the R16F height and
	 *  RGBA8 packed baked textures, and compute the BakedDepthMax / BakedVelocityMaxSpeed decode scalars. Shared by
	 *  Bake() and the legacy-layout migration. Foam is optional (zero-filled if FoamValues size doesn't match). */
	void BuildBakedSurfaceTextures(const TArray<FFloat16Color>& SimGrid, const TArray<FFloat16>& FoamValues, int32 SizeX, int32 SizeY);

	/** Migrate a legacy single-RGBA16F-surface + separate-foam bake to the split R16F height + RGBA8 packed layout,
	 *  re-deriving from the serialized sparse sim data (+ legacy foam texture Source). No re-bake / no VT readback. */
	void MigrateBakedTexturesToSplitLayout();

	/** Apply the baked normal texture's final settings (linear, BC5, and the VT trio under bUseVirtualTextures) in a
	 *  single gated edit. Shared by Bake() and the legacy normal-encoding migration. */
	void ApplyBakedNormalTextureSettings(UTexture2D* Texture);

	/** Transcode a legacy baked normal texture - uncompressed RGBA16F holding signed world-space XYZ - into the
	 *  0-1 encoded XY that BC5 and UnpackNormalMap expect, reusing its editor Source. No re-bake needed. */
	void MigrateBakedNormalTextureEncoding();

	/** Rebuild the baked input-paint textures (SimPaintTexture, and MaterialPaintTexture + its non-VT
	 *  MaterialPaintSeedTexture companion) from the given working canvases, applying the same SRGB/compression/VT
	 *  settings as a bake. When bUseVirtualTextures is set, MaterialPaintTexture is re-virtualized. A null canvas
	 *  leaves the corresponding texture untouched. Shared by BakeInputPaintTextures() and the domain resample. */
	void BuildPaintTexturesFromRTs(UTextureRenderTarget2D* SimRT, UTextureRenderTarget2D* MaterialRT);

	/** Rebuild MaterialPaintTexture from its unextrapolated seed through a transient canvas, so a bake or a
	 *  FoamFalloffDistance edit re-applies the current foam falloff when there is no working paint canvas this session. */
	void RebuildMaterialPaintFromSeed();

	/** Re-apply FoamFalloffDistance to the existing bake without re-simulating: the simulated foam (see
	 *  ReapplyBakedFoamFalloff) and the painted foam mask. */
	void ReapplyFoamFalloff();

	/** Re-extrapolate the packed texture's foam alpha in place from BakedFoamSourceTexture. A bake that predates the
	 *  stored copy and carries no falloff has raw alpha, which is captured as the source on first use. */
	void ReapplyBakedFoamFalloff();

	/** Re-bind the water bodies' material parameters to the current baked and painted textures, without the Niagara
	 *  reinitialization UpdateRenderState() performs, so a live sim keeps running. */
	void RefreshWaterBodyMaterialParameters();

	/** Keep the unextrapolated simulated foam so FoamFalloffDistance can be re-applied later. FoamValues must hold
	 *  SizeX * SizeY values. */
	void StoreBakedFoamSource(const TArray<FFloat16>& FoamValues, int32 SizeX, int32 SizeY);

	/** Remap the baked input-paint textures from the domain they were authored in (Old*) into a new world-aligned
	 *  sim domain (New*), so painted strokes stay fixed in world space when a Rebuild changes the bounding box.
	 *  The textures are UV-space over the sim region, so a bbox change would otherwise slide/rescale them. Both
	 *  SimPaintTexture and MaterialPaintTexture are remapped; a virtual MaterialPaintTexture is resampled via its
	 *  non-VT MaterialPaintSeedTexture companion and written back as a VT. Content pushed outside the new domain
	 *  is clipped to unpainted. No-op when nothing is painted, the old domain is degenerate, or the domain is
	 *  unchanged within tolerance. */
	void ResampleInputPaintForNewDomain(const FVector& OldOrigin, const FVector2D& OldWorldSize, const FVector& NewOrigin, const FVector2D& NewWorldSize, const FIntPoint& NewRes);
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
