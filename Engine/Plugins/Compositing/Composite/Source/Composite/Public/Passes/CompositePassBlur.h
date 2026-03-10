// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"

#include "CompositePassBlur.generated.h"

#define UE_API COMPOSITE_API

/** Blur method type. */
UENUM(BlueprintType)
enum class ECompositePassBlurMethod : uint8
{
	Gaussian,
};

/** Blur composite pass. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Blur Pass"))
class UCompositePassBlur : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassBlur(const FObjectInitializer& ObjectInitializer);

	/** Destructor */
	UE_API ~UCompositePassBlur();

	UE_API virtual bool IsActive() const override;

	UE_API virtual bool GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

public:
    /** Blur pass method. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite")
    ECompositePassBlurMethod Method;

	/** Size of the blur in pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (ClampMin = "1", UIMin = "1", UIMax = "64"))
	int32 Radius = 1;
};

#undef UE_API
