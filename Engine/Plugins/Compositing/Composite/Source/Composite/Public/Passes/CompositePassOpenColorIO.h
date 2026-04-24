// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "CompositePassBase.h"
#include "Passes/CompositeCorePassMergeProxy.h"

#include "OpenColorIOColorSpace.h"

#include "CompositePassOpenColorIO.generated.h"

#define UE_API COMPOSITE_API

/**
 * Applies an OpenColorIO color transform to the layer input.
 * Typically used for color-space conversion or to apply a view transform.
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "OpenColorIO"))
class UCompositePassOpenColorIO : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassOpenColorIO(const FObjectInitializer& ObjectInitializer);
	/** Destructor */
	UE_API ~UCompositePassOpenColorIO();

	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

public:
	/** Color conversion settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite")
	FOpenColorIOColorConversionSettings ColorConversionSettings;

	/** Color is divided by its alpha channel before the color transform, and multiplied again after. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Composite")
	bool bUnpremult;
};

#undef UE_API
