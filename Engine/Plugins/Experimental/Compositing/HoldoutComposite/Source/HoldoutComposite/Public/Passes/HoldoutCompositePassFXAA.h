// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HoldoutCompositePassBase.h"

#include "HoldoutCompositePassFXAA.generated.h"

/* FXAA holdout composite pass, mostly useful for applying on the composite render pass for CG/Motion Graphics. */
UCLASS(BlueprintType, Blueprintable, editinlinenew, CollapseCategories, meta=(DisplayName="FXAA Pass"))
class HOLDOUTCOMPOSITE_API UHoldoutCompositeFXAAPass : public UHoldoutCompositePassBase
{
	GENERATED_BODY()

public:
	/* Constructor */
	UHoldoutCompositeFXAAPass(const FObjectInitializer& ObjectInitializer);
	
	/* Destructor */
	~UHoldoutCompositeFXAAPass();

	/* Toggle to ensure FXAA always gammatizes colors before processing, if necessary. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	bool bLinearSourceColors;

	/* FXAA quality control, matching the "r.fxaa.quality" console variable values. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta=(ClampMin="0", ClampMax="5", UIMin = "0", UIMax = "5"))
	int32 Quality;

	virtual bool GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const override;
};

