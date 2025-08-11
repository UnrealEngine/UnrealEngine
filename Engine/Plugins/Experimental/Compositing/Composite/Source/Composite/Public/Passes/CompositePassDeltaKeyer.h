// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"

#include "CompositePassDeltaKeyer.generated.h"

#define UE_API COMPOSITE_API

UENUM(BlueprintType)
enum class ECompositeDeltaKeyerDespillMethod : uint8
{
	None = 0,
	Default = 1,
	GreenAverage = 2,
	BlueAverage = 3,
};

/**
 * Chromaticity color keyer based on color distances in (L)UV color space, with spill removal support.
 * Assumes input is in linear working color space.
*/
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Delta Keyer Pass"))
class UCompositePassDeltaKeyer : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassDeltaKeyer(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor */
	UE_API ~UCompositePassDeltaKeyer();

	UE_API virtual bool GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyThatWillChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

public:
	/** Background key color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (OnlyUpdateOnInteractionEnd, EditCondition = "CleanPlate == nullptr"))
	FLinearColor KeyColor;

	/**
	 * Clean plate background for calculating color differences, replacing the static key color.
	 * Resolution must match the composite actor render resolution.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	TObjectPtr<UTexture> CleanPlate;

	/**
	 * A color tolerance range for keying, measured as the distance between the input & key color.
	 * The minimum tolerance will be fully keyed, while the maximum fully opaque.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 2.0f))
	FVector2f ColorTolerance;

	/** Thresholds any alpha value outside the specified range to zero or one respectively, with linear interpolation in-between. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.0f))
	FVector2f AlphaThreshold;

	/** Whether or not to include lightness/luminance in the color tolerance calculation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.0f))
	float ChromaticityOnly;

	/** Despill method, to remove/neutralize the residual key color spill on the subject. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	ECompositeDeltaKeyerDespillMethod DespillMethod;

	/** Strength of the spill reduction, 0.0: none, 1.0: full. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.0f))
	float DespillStrength;

	/** Gamma adjustment for the edge fringe between full translucency & full opacity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (ClampMin = 0.1f, ClampMax = 4.0))
	float FringeGamma;

	/** Vizualize the alpha key. */
	UPROPERTY(EditAnywhere, Transient, Category = "")
	bool bVisualizeAlpha;

	/** Invert the alpha key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	bool bInvertAlpha;

#if WITH_EDITOR
	/** Flag tracking whether we disabled throttling to later restore it. */
	bool bEditorThrottleDisabled = false;
#endif
};

#undef UE_API

