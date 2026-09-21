// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "CoreMinimal.h"
#include "Engine/Texture2DDynamic.h"
#include "GameFramework/Actor.h"
#include "GridSampleGrassSettings.h"
#include "GridSampleGrassComponent.generated.h"

GRIDSAMPLEGRASS_API DECLARE_LOG_CATEGORY_EXTERN(LogGridSampleGrass, Log, All);

enum class EDataValidationResult : uint8;
class FDataValidationContext;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USplineComponent;
class UTexture2D;

#if WITH_EDITORONLY_DATA
namespace GridSampleGrassMaterialValidation
{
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

/** A flat field of grass, centered on this component and lying at its height. */
UCLASS(MinimalAPI, ClassGroup = Rendering, meta = (BlueprintSpawnableComponent), HideCategories = (Collision, Physics))
class UGridSampleGrassComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UGridSampleGrassComponent();

	/** All the settings for this field. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ShowOnlyInnerProperties))
	FGridSampleGrassTuning Tuning;

	/** Half the width and depth of the grass rectangle in cm, measured out from this component. */
	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ClampMin = 100.0))
	FVector2D PlaneHalfExtentCm = FVector2D(10000.0, 10000.0);

	/** Optional closed outline, grass grows inside it. The grass actor re-bakes when a drag ends; press Rebuild Coverage Mask when driving this component from elsewhere. */
	UPROPERTY(EditAnywhere, Category = "Grass")
	TObjectPtr<USplineComponent> CoverageSpline;

	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void CreateDefaultCoverageShape();

	/** Deletes the outline so grass fills the whole rectangle again. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void ClearCoverageShape();

	/** Updates the grass to match the outline. The grass actor does this when a drag ends; use it when changing the outline from code. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Grass")
	void RebuildCoverageMask();

	//~ Begin UPrimitiveComponent Interface
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void OnRegister() override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif
	//~ End UPrimitiveComponent Interface
	/** Set parameters here to drive the blades at runtime.*/
	UFUNCTION(BlueprintPure, Category = "Grass")
	UMaterialInstanceDynamic* GetBladeMaterial() const { return BladeMID; }
	UTexture2D* GetSplineCoverageMask() const { return SplineMaskTexture; }
	/** The outline's bounds, not the plane rect, plus the cm its 0.5 = boundary encoding spans. */
	FVector2f GetSplineMaskCenterCm() const { return SplineMaskCenterCm; }
	FVector2f GetSplineMaskHalfExtentCm() const { return SplineMaskHalfExtentCm; }
	float GetSplineMaskDistanceRangeCm() const { return SplineMaskDistanceRangeCm; }
	/** Card material instance. Null until a card ring exists, since the atlas is only allocated then.*/
	UFUNCTION(BlueprintPure, Category = "Grass")
	UMaterialInstanceDynamic* GetImpostorMaterial() const { return ImpostorMID; }
	UTexture2DDynamic* GetImpostorAtlas() const { return ImpostorAtlasRT; }

private:
#if WITH_EDITOR
	/** Fills the read-only Resolved* display strings inside Tuning, one per ring set entry. */
	void RefreshResolvedSummaries();
#endif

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
	float SplineMaskDistanceRangeCm = 1.0f;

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
};
