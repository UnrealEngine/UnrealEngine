// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HoldoutCompositePassBase.h"

#include "HoldoutCompositePassMaterial.generated.h"

class UMaterialInterface;

/* Post-process material holdout composite pass. */
UCLASS(BlueprintType, Blueprintable, editinlinenew, CollapseCategories, meta = (DisplayName = "Post-Process Material Pass"))
class HOLDOUTCOMPOSITE_API UHoldoutCompositePassMaterial : public UHoldoutCompositePassBase
{
	GENERATED_BODY()

public:
	/* Constructor */
	UHoldoutCompositePassMaterial(const FObjectInitializer& ObjectInitializer);

	/* Destructor */
	~UHoldoutCompositePassMaterial();

	/* Post-process material to execute. Input0 is connected to SceneTexture's PostprocessInput0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	TObjectPtr<UMaterialInterface> PostProcessMaterial;

	virtual bool GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const override;
};

