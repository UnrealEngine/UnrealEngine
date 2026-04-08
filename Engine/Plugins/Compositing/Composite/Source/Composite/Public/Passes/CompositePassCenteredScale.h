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

/** Convenience pass to re-scale footage (with black bars) inside its container texture. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Centered Scale"))
class UCompositePassCenteredScale : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassCenteredScale(const FObjectInitializer& ObjectInitializer);

	/** Destructor */
	UE_API ~UCompositePassCenteredScale();

	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

	UE_API virtual bool GetIsActive() const override;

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

	/** Automatically remove overscan by reading the camera's overscan value. */
	UPROPERTY(BlueprintReadWrite, Category = "Composite")
	bool bRemoveOverscan;

private:
	/** Cached scale UV computed in GetIsActive() and reused in GetProxy(). Reset after consumption. */
	mutable TOptional<FVector2f> CachedScaleUV;
};

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			using namespace CompositeCore;

			/** Render-thread proxy for the centered-scale pass. Remaps input UVs around the viewport center: UV_in = (UV_out − 0.5) * ScaleUV + 0.5. */
			class FCenteredScalePassProxy : public FCompositeCorePassProxy
			{
			public:
				IMPLEMENT_COMPOSITE_PASS(FCenteredScalePassProxy);

				using FCompositeCorePassProxy::FCompositeCorePassProxy;

				/** Adds the centered-scale RDG pass; bilinear-resamples the input with UVs remapped around the viewport center and returns the scaled output. */
				FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

				/** Per-axis UV scale factor. Values > 1 zoom in; values < 1 zoom out. (1, 1) is identity. */
				FVector2f ScaleUV = FVector2f::One();
			};
		}
	}
}

#undef UE_API
