// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"

#include "CompositePassDeltaKeyer.generated.h"

#define UE_API COMPOSITE_API

UENUM(BlueprintType)
enum class ECompositeDeltaKeyerVisualization : uint8
{
	None = 0,
	Alpha = 1,
	Fill = 2,
	NoPremult = 3,
};

/**
 * Color keyer with clean plate & spill removal support.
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
	/** Background key color. Always set as we currently determine R/G/B backing type from its maximum channel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (OnlyUpdateOnInteractionEnd))
	FLinearColor KeyColor;

	/**
	 * Clean plate background for calculating color differences, refining the static key color.
	 * Resolution must match the composite actor render resolution.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	TObjectPtr<UTexture> CleanPlate;

	/** Weights of the non-backing channels affecting the keying matte hardness. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.5f))
	FVector3f ChannelWeights;

	/** Thresholds any alpha value outside the specified range to zero or one respectively, with linear interpolation in-between. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.0f))
	FVector2f AlphaThreshold;

	/** Strength of the spill reduction, 0.0: none, 1.0: full. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (UIMin = 0.0f, UIMax = 1.0f))
	float DespillStrength;

	/** Vizualize the alpha key or fill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	ECompositeDeltaKeyerVisualization Visualization;

	/** Invert the alpha key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	bool bInvertAlpha;

#if WITH_EDITOR
	/** Flag tracking whether we disabled throttling to later restore it. */
	bool bEditorThrottleDisabled = false;
#endif
};

#undef UE_API

