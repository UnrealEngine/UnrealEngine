// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"

#include "CompositePassCenteredScale.generated.h"

#define UE_API COMPOSITE_API

/** Primary scale calculation mode. */
UENUM(BlueprintType)
enum class ECompositePassScaleMode : uint8
{
	/** Disabled */
	None,

	/** Automatically derive aspect ratio from the parent layer media texture & composite actor camera. */
	Automatic,

	/** Scale based on the difference between container & content aspect ratios. */
	AspectRatio,

	/** Remove black bar padding by specifying pixels to crop on each axis. */
	Unpad,

	/** Manually define the scale factor.*/
	Manual,
};

/** Overscan uncrop derivation mode. */
UENUM(BlueprintType)
enum class ECompositePassOverscanUncropMode : uint8
{
	/** Disabled */
	None,

	/** Automatically derive the overscan crop factor from the parent composite actor camera reference. */
	Automatic,

	/** Manually define the overscan crop factor.*/
	Manual,
};

/** Convenience pass to re-scale footage (with black bars) inside its container texture. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Centered Scale Pass"))
class UCompositePassCenteredScale : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassCenteredScale(const FObjectInitializer& ObjectInitializer);

	/** Destructor */
	UE_API ~UCompositePassCenteredScale();

	UE_API virtual bool GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

	UE_API virtual bool IsActive() const override;

	/** Calculate the final texture UV scale. */
	UFUNCTION(BlueprintCallable, Category = "Composite")
	UE_API FVector2f CalculateScale() const;

public:
	/** How to scale-fit the video content into the camera viewport. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite")
	ECompositePassScaleMode ScaleMode;

	/** Container (source) aspect ratio, as width:height (e.g. 16:9). Automatic derives this from the plate texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "ScaleMode == ECompositePassScaleMode::AspectRatio", EditConditionHides))
	FVector2f ContainerAspectRatio;

	/** Content (target) aspect ratio, typically matching the cine camera, as width:height (e.g. 16:9). Automatic derives this from the camera component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "ScaleMode == ECompositePassScaleMode::AspectRatio", EditConditionHides))
	FVector2f ContentAspectRatio;

	/** How to resolve aspect ratio mismatch. Scales only the mismatched axis, or both axes equally. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "ScaleMode == ECompositePassScaleMode::Automatic || ScaleMode == ECompositePassScaleMode::AspectRatio", EditConditionHides))
	bool bScaleSingleAxis;

	/** Pixels of black bar padding to crop from each side, per axis. For example, (656, 0) removes 656px of pillarbox from left and right. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "ScaleMode == ECompositePassScaleMode::Unpad", EditConditionHides, ClampMin = "0", UIMax = "500"))
	FIntPoint UnpadPixels;

	/** Manual scale factor per axis. Values > 1 zoom in, values < 1 zoom out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "ScaleMode == ECompositePassScaleMode::Manual", EditConditionHides))
	FVector2f ManualScale;

	/** Uncrop calculation mode used to uncrop a viewport cropped in by overscan. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite")
	ECompositePassOverscanUncropMode OverscanUncropMode;

	/** Manual overscan to uncrop, with values from 0.0 to 1.0 matching the source camera overscan. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (EditCondition = "OverscanUncropMode == ECompositePassOverscanUncropMode::Manual", EditConditionHides, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Overscan;

private:
	/** Cached scale UV computed in IsActive() and reused in GetProxy(). Reset after consumption. */
	mutable TOptional<FVector2f> CachedScaleUV;
};

#undef UE_API
