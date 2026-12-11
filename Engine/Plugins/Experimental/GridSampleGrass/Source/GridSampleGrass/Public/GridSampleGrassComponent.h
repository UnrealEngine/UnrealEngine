// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "CoreMinimal.h"
#include "Engine/Texture2DDynamic.h"
#include "GameFramework/Actor.h"
#include "GridSampleGrassExclusion.h"
#include "GridSampleGrassSettings.h"
#include "GridSampleGrassPreset.h"
#include <atomic>
#include "GridSampleGrassComponent.generated.h"

GRIDSAMPLEGRASS_API DECLARE_LOG_CATEGORY_EXTERN(LogGridSampleGrass, Log, All);

enum class EDataValidationResult : uint8;
class FDataValidationContext;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USplineComponent;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;
class UWorld;
class ALandscapeProxy;
class ULandscapeComponent;
class ULandscapeHeightfieldCollisionComponent;
class UGridSampleGrassPreset;
struct FGridSampleGrassMemberOutline;

/** Captured Landscape window. Red stores normalized height, or -1 for missing terrain.
 * It is copied from the Landscape heightmaps on the GPU, so only shaders can read it. */
struct FGridSampleGrassHeightWindow
{
	/** Owned by the grass component, so do not keep this pointer. Null when no terrain is available. */
	UTexture* Texture = nullptr;
	FVector2D CenterCm = FVector2D::ZeroVector;
	FVector2D HalfExtentCm = FVector2D::ZeroVector;
	float MinWorldZCm = 0.0f;
	float MaxWorldZCm = 0.0f;
	/** Every coarse Landscape LOD packed in one texture, same encoding as the window, so far grass sits on the LOD the Landscape draws. Null for other height sources. */
	UTexture* LandscapeLodPackedTexture = nullptr;
	FGridSampleGrassLandscapeLodPackedLayout LandscapeLod;
};

#if WITH_EDITOR
namespace GridSampleGrassMaterialValidation
{
	/** Reads the material's expressions, whose classes exist only with the editor. */
	bool UsesSharedGrassAtlasSampler(UMaterialInterface* Material);
}
#endif

/** A texel of guard space at the coarsest mip keeps trilinear footprints inside each tile. */
struct FGridSampleGrassAtlasLayout
{
	explicit FGridSampleGrassAtlasLayout(int32 InCaptureSize)
		: CaptureSize(FMath::Max(InCaptureSize, 1))
	{
		int32 MipSize = CaptureSize;
		// Stop at eight interior texels and support authored non-power-of-two tile sizes.
		while (MipSize >= 16 && (MipSize & 1) == 0)
		{
			MipSize /= 2;
			++NumMips;
		}
		Padding = 1 << (NumMips - 1);
		Stride = CaptureSize + 2 * Padding;
	}

	int32 CaptureSize;
	int32 NumMips = 1;
	int32 Padding;
	int32 Stride;
};

/** Transient atlas with an explicit mip count. No automatic whole-atlas mip generation. */
UCLASS(Transient)
class UGridSampleGrassImpostorAtlas : public UTexture2DDynamic
{
	GENERATED_BODY()

public:
	void InitAtlas(int32 InCaptureSize, int32 NumAzimuths, int32 NumTypes);
	virtual FTextureResource* CreateResource() override;
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	int32 CaptureSize = 0;
};

/** A grass field that grows on a plane by default, or on Landscape terrain when enabled. */
UCLASS(MinimalAPI, ClassGroup = Rendering, meta = (BlueprintSpawnableComponent), HideCategories = (Collision, Physics))
class UGridSampleGrassComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UGridSampleGrassComponent();

	/** Switch grass placement between Landscape terrain and the grass plane. */
	UFUNCTION(BlueprintSetter, Category = "Grass|Height")
	GRIDSAMPLEGRASS_API void SetLandscapeHeightEnabled(bool bEnabled);

	UFUNCTION(BlueprintGetter, Category = "Grass|Height")
	bool IsLandscapeHeightEnabled() const { return bLandscapeHeightEnabled; }

	/** Queue a height refill and recheck exclusions that depend on ground height. Call after editing Landscape from code. */
	UFUNCTION(BlueprintCallable, Category = "Grass|Height")
	GRIDSAMPLEGRASS_API void RequestHeightRefresh();

	/** The window the proxy renders with, for materials that sample the same terrain. */
	GRIDSAMPLEGRASS_API FGridSampleGrassHeightWindow GetHeightWindow() const;

	uint32 GetHeightRevision() const { return HeightRevision; }
	/** Radius around a root that covers the whole blade or card. Used for terrain bounds and compute culling. */
	float GetHeightPlacementRadiusCm() const;

	/** Shared grass settings. Compatible patches with matching preset settings draw as one field. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass")
	TObjectPtr<UGridSampleGrassPreset> Preset;

	/** All the settings for this field. Hidden while a preset is set, edit the preset instead. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ShowOnlyInnerProperties, EditCondition = "Preset == nullptr", EditConditionHides))
	FGridSampleGrassTuning Tuning;

	/** Half the width and depth of the grass rectangle in cm, measured out from this component. 0 leaves that axis unbounded, so the grass follows the camera along it. With both axes above 0 the grass turns and tilts with this component. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ClampMin = 0.0))
	FVector2D PlaneHalfExtentCm = FVector2D(10000.0, 10000.0);

	/** Hides this grass for any camera below the field, for example a replay camera under a stadium pitch. Ignored on Landscape terrain. */
	UPROPERTY(EditAnywhere, Category = "Grass")
	bool bHideBelowField = false;

	/** The grass hides once the camera drops below this height, in cm, above the nearest grass surface. Negative lets the camera dip under the surface first. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (EditCondition = "bHideBelowField"))
	float HideBelowFieldOffsetCm = 0.0f;

	/** Optional closed outline, grass grows inside it. The grass actor re-bakes when a drag ends; press Rebuild Coverage Mask when driving this component from elsewhere. */
	UPROPERTY(EditAnywhere, Category = "Grass")
	TObjectPtr<USplineComponent> CoverageSpline;

	/** Splines that remove grass on both planes and Landscape terrain. Open splines close back to their first point. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grass|Exclusions")
	TArray<TObjectPtr<USplineComponent>> ExclusionSplines;

	/** Adds a rectangular exclusion spline that can be shaped in the viewport. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass|Exclusions")
	void AddExclusionShape();

	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void CreateDefaultCoverageShape();

	/** Deletes the outline so grass fills the whole rectangle again. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void ClearCoverageShape();

	/** Updates the grass to match the outline. The grass actor does this when a drag ends; use it when changing the outline from code. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void RebuildCoverageMask();

	/** Saves these settings as a preset next to the level and switches to it. Greyed out while a preset is set. */
	UFUNCTION()
	void CreatePreset();

	/** Opens the preset asset. Its settings apply to every grass actor using it. Greyed out without a preset. */
	UFUNCTION()
	void EditPreset();

	/** Copies the preset for this actor alone, so you can change it without touching the others. Greyed out without a preset. */
	UFUNCTION()
	void MakePresetUnique();

	/** Update exclusions without rebaking the fixed coverage outline or rebuilding the proxy. */
	GRIDSAMPLEGRASS_API void RefreshExclusionsFromFootprints(const GridSampleGrassExclusion::FFootprintsBySource& FootprintsBySource);

	/** XY area where exclusion shapes can still affect this field, including the coverage sampling margin. */
	FBox2f GetExclusionReachAreaXY() const;

	/** Re-tests ground-gated exclusions when Landscape collision inside their reach appears or goes away. */
	void NotifyLandscapeCollisionChanged(TConstArrayView<FBox2f> ChangedAreasXY);

	/** True for a hidden field made by the preset registry. It grows grass only inside its grass actors' outlines. */
	bool IsChunkField() const { return bRegistryField; }
	const FGridSampleGrassChunkShapes& GetChunkShapes() const { return ChunkShapes; }
	/** Called by the field registry with an immutable settings copy before registering. */
	void InitChunkField(UGridSampleGrassPreset& FieldPresetAsset, bool bLandscape, bool bHideBelow, float HideBelowOffsetCm, FGridSampleGrassChunkShapes&& Shapes);
	/** Called by the preset registry when grass actors change. Updates the proxy without rebuilding it. */
	void SetChunkShapes(FGridSampleGrassChunkShapes&& Shapes);
	/** True when this grass joins its preset's shared field. Unbounded grass has no outline, so it keeps its own field with the preset's look. */
	bool IsPresetMember() const { return Preset && !HasUnboundedAxis() && !IsChunkField(); }
	/** True for rotated grass without a preset and with both Plane Half Extent axes above 0. It grows inside its own outline on its own plane, the way a preset field draws one grass actor. */
	GRIDSAMPLEGRASS_API bool DrawsOwnOutline() const;
	/** True when outlines and planes decide where grass grows: preset fields, and rotated grass without a preset. */
	bool UsesChunkShapes() const { return IsChunkField() || DrawsOwnOutline(); }
	/** The preset's settings when a preset is set, otherwise our own. */
	const FGridSampleGrassTuning& GetDrawTuning() const;
	/** Fills in the world-space outline, from the coverage spline or the rectangle. Returns why it grows nothing, if so. */
	EGridSampleGrassMemberIssue BuildMemberOutline(FGridSampleGrassMemberOutline& OutOutline) const;
	/** Set by the preset registry. Shown in Map Check and the editor outline. */
	void SetMemberIssue(EGridSampleGrassMemberIssue Issue);

	//~ Begin UPrimitiveComponent Interface
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual bool RequiresGameThreadEndOfFrameRecreate() const override;
	virtual void BeginPlay() override;
	virtual void OnUpdateTransform(EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport = ETeleportType::None) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void SendRenderDynamicData_Concurrent() override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void CheckForErrors() override;
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif
	//~ End UPrimitiveComponent Interface
	/** Runtime blade material, shared by every patch in this field, including identical presets. A patch that changes field, for example through its preset, layer or hide settings, uses the new field's material. */
	UFUNCTION(BlueprintPure, Category = "Grass")
	GRIDSAMPLEGRASS_API UMaterialInstanceDynamic* GetBladeMaterial() const;
	/** The name r.GridSampleGrass.DebugField matches and r.GridSampleGrass.ListFields prints: the actor's name, or the field's name for a preset field. */
	FString GetDebugFieldName() const;
	UTexture2D* GetSplineCoverageMask() const { return SplineMaskTexture; }
	const GridSampleGrassExclusion::FPackedShapes& GetPublishedExclusions() const { return PublishedExclusions; }
	/** The outline bounds and the distances encoded by the mask. Alpha clips roots, green feathers density and blue scales clumps. */
	FVector2f GetSplineMaskCenterCm() const { return SplineMaskCenterCm; }
	FVector2f GetSplineMaskHalfExtentCm() const { return SplineMaskHalfExtentCm; }
	float GetSplineMaskFeatherRangeCm() const { return SplineMaskFeatherRangeCm; }
	float GetSplineMaskFalloffRangeCm() const { return SplineMaskFalloffRangeCm; }
	/** Runtime card material, shared by every patch in the field and swapped like the blade material when a patch changes field. Null until a card ring exists. */
	UFUNCTION(BlueprintPure, Category = "Grass")
	GRIDSAMPLEGRASS_API UMaterialInstanceDynamic* GetImpostorMaterial() const;
	UTexture2DDynamic* GetImpostorAtlas() const { return ImpostorAtlasRT; }

private:
	/** Use the setter so the feed and proxy stay in sync. Details panel edits handle this by re-registering the component. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsLandscapeHeightEnabled, BlueprintSetter = SetLandscapeHeightEnabled, Getter = IsLandscapeHeightEnabled, Setter = SetLandscapeHeightEnabled, Category = "Grass|Height", meta = (DisplayName = "Enable Heightmap", AllowPrivateAccess = "true"))
	bool bLandscapeHeightEnabled = false;

	uint32 HeightRevision = 0;
	/** Outlines and planes of a preset field, see IsChunkField. */
	FGridSampleGrassChunkShapes ChunkShapes;
	/** Set once by the preset registry. Stays set when all grass actors leave, so the field draws nothing rather than a plain rectangle. */
	bool bRegistryField = false;
	/** What the current proxy was built for, so turning the grass to or from level swaps between the baked mask and its own outline. */
	bool bDrawingOwnOutline = false;
	/** Rebuilds the outline and plane of rotated grass without a preset, see DrawsOwnOutline. */
	void RefreshOwnOutline();
	EGridSampleGrassMemberIssue MemberIssue = EGridSampleGrassMemberIssue::None;
	/** Tells the shared field to pick up our new outline or placement next tick. */
	void MarkPresetFieldDirty();
	void GatherFieldMember(FGridSampleGrassMemberData& Data) const;
	/** The outline in component space, flat on the component's plane. The rectangle crops the spline, like grass without a preset. */
	void GetMemberOutlineLocal(TArray<FVector2D>& OutOutlineCm, bool bCropToRectangle = true) const;
#if WITH_EDITOR
	/** The placement problem Map Check reports, empty when there is none. */
	FText GetPlacementIssue() const;
	UGridSampleGrassPreset* CreatePresetAsset(const FGridSampleGrassTuning& SourceTuning);
#endif
	/** Bake the fixed coverage outline, without exclusions. */
	void BakeOutlineMask();

	/** Last published exclusions, also used when creating a new proxy. */
	GridSampleGrassExclusion::FPackedShapes PublishedExclusions;
	/** Keep nearby footprints so ground changes can recheck them without another world scan. */
	TArray<GridSampleGrassExclusion::FFootprint> ReachingFootprints;
	/** True if a nearby footprint depends on ground height and needs rechecking when the ground changes. */
	bool bHasGroundTestedExclusions = false;
	/** Send footprints that pass the ground check to the proxy, only when the result changes. */
	void PublishExclusions();
	/** Ground check answers by footprint, as how much of the cut applies from 0 to 1. Cleared when the ground changes. */
	TMap<uint32, float> NearGroundCache;
	double NearGroundCachePlaneZCm = 0.0;
	bool bNearGroundCacheUsesLandscape = false;

	/** Runtime state of the built-in Landscape height feed. */
	struct FLandscapeFeedState
	{
		/** Align texel centres with Landscape vertices. Vertex i is at WindowOriginCm + i * SpacingCm. */
		FVector2D WindowOriginCm = FVector2D::ZeroVector;
		/** Camera area at the last capture, used to measure camera movement without texture snapping affecting it. */
		FBox2D LastViewsXY = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
		double SpacingCm = 0.0;
		int32 WindowTexels = 0;
		/** Height range the texture is normalized against, valid while bPublished. */
		float MinZCm = 0.0f;
		float MaxZCm = 0.0f;
		/** Margin used for this capture. Refill if the window needs more margin. */
		float MarginCm = 0.0f;
		float SecondsSinceRefill = 0.0f;
		/** Number of refills in a row where at least one heightmap was still streaming in. */
		int32 FailedRefills = 0;
		/** True when the texture contains the current height window. False when no terrain is available. */
		bool bPublished = false;
		bool bRetryPending = false;
		bool bRefillRequested = true;
		/** Set by refresh requests and periodic refills, which can change heights without changing the copy jobs. */
		bool bContentChanged = true;
		/** Signature of the last published copy jobs, so a retry that finds the same heightmaps does not republish. */
		uint32 PublishedJobsHash = 0;
		/** Set on the render thread when a texture was gone or its size no longer matched the layout, so the next tick retries. */
		TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> CopySkipped;
		/** Warn once per proxy and reason, so one skipped tile does not hide warnings for another. */
		TSet<FString> WarnedLandscapes;
		/** Packed coarse LOD heights published with the window, invalid when the Landscape cannot use them. */
		FGridSampleGrassLandscapeLodPackedLayout LodLayout;
	};
	FLandscapeFeedState LandscapeFeed;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> LandscapeFeedTexture;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> LandscapeLodPackedTexture;

	/** False for worlds that never draw, including a dedicated server running inside the editor. */
	bool CanWorldRender() const;
	bool IsLandscapeFeedActive() const;
	/** Enable ticking only while Landscape height or an unbounded axis needs the camera. */
	void UpdateLandscapeFeed();
	/** Warn and return false for Landscapes whose grid does not run along +X and +Y with square cells. */
	bool IsLandscapeSupported(const ALandscapeProxy& Proxy);
	TArray<const ULandscapeHeightfieldCollisionComponent*> GatherLandscapeCollision();
	TArray<const ULandscapeComponent*> GatherLandscapeComponents();
	void RefillLandscapeFeed(const FBox2D& ViewsXY);
	/** Send the current height window to the proxy, or clear it when no terrain is available. */
	void PublishLandscapeFeed(bool bHasTerrain);
	/** XY box around every local player's camera, a single point with one player. Feeds the height window and unbounded axes. */
	FBox2D GetViewAreaXY() const;
	/** Half the grid width in cm, using the larger of the authored and quality-scaled resolution. */
	double GetGridHalfExtentCm() const;
	bool HasUnboundedAxis() const { return PlaneHalfExtentCm.X <= 0.0 || PlaneHalfExtentCm.Y <= 0.0; }
	/** XY area the grass can occupy, grown by PaddingCm. Unbounded axes cover the grid around FollowAreaXY until a camera moves on. */
	FBox2D GetGrassAreaXY(const FVector2D& ComponentXY, double PaddingCm) const;
	/** Camera area unbounded axes are centred on, moved once a camera has travelled half the grid past it. */
	FBox2D FollowAreaXY = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
	void WarnSkippedLandscape(const ALandscapeProxy& Proxy, const TCHAR* Reason);

	/** Mask baked from CoverageSpline; null when no usable spline is assigned. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SplineMaskTexture;

	/** Keeps the outgoing mask alive, the old proxy binds its resource until the render state rebuild. Only the next bake replaces it. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> PreviousSplineMaskTexture;

	/** Inputs the cached mask was baked from, so reregistering does not redo the rasterisation. */
	uint32 BakedCoverageHash = 0;

	/** True when the last bake enclosed no area, so the null-mask outcome is cached instead of re-rasterizing every register. */
	bool bBakedCoverageIsEmpty = false;

	FVector2f SplineMaskCenterCm = FVector2f::ZeroVector;
	FVector2f SplineMaskHalfExtentCm = FVector2f(1.0f, 1.0f);
	float SplineMaskFeatherRangeCm = 1.0f;
	float SplineMaskFalloffRangeCm = 1.0f;

	/** Blade material instance, so parameters can be driven while the game runs. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BladeMID;

	/** Masked card material instance with the runtime capture atlas bound as GrassAtlas. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ImpostorMID;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2DDynamic> ImpostorAtlasRT;
};

/** Convenience actor wrapping a UGridSampleGrassComponent. */
UCLASS(MinimalAPI)
class AGridSampleGrassActor : public AActor
{
	GENERATED_BODY()

public:
	AGridSampleGrassActor();

	UPROPERTY(VisibleAnywhere, Category = "Grass")
	TObjectPtr<UGridSampleGrassComponent> GrassComponent;

	/** The outline of the grass zone. It starts with no points, so grass fills the whole rectangle until you press Create Default Coverage Shape. */
	UPROPERTY(VisibleAnywhere, Category = "Grass")
	TObjectPtr<USplineComponent> CoverageSpline;

	/** Creates a starting rectangle outline just inside the grass rectangle, so there is something to drag in the viewport. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void CreateDefaultCoverageShape();

	/** Deletes the outline so grass fills the whole rectangle again. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void ClearCoverageShape();

	/** Updates the grass to match the outline. The grass actor does this when a drag ends; use it when changing the outline from code. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void RebuildCoverageMask();

#if WITH_EDITOR
	//~ Begin AActor Interface
	virtual void PostEditMove(bool bFinished) override;
	//~ End AActor Interface
#endif

	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass|Exclusions")
	void AddExclusionShape();
};
