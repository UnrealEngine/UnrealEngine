// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"

#include "CompositePassMasking.generated.h"

#define UE_API COMPOSITE_API

/** Color channel. */
UENUM(BlueprintType)
enum class ECompositeColorChannel : uint8
{
	Red,
	Green,
	Blue,
	Alpha
};

/** Alpha masking pass. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Masking Pass"))
class UCompositePassMasking : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassMasking(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor */
	UE_API ~UCompositePassMasking();

	UE_API virtual bool IsActive() const override;

	UE_API virtual bool GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

public:
	/** Masking texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite", meta = (AllowedClasses = "/Script/Engine.Texture2D, /Script/MediaAssets.MediaTexture"))
	TObjectPtr<UTexture> MaskTexture;

	/** Color channel used as the mask source. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite")
	ECompositeColorChannel MaskSource;

	/** Color is divided by its alpha channel before masking, and multiplied again after. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite")
	bool bUnpremult;

	/** Invert mask alpha. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite")
	bool bInvert;
};

#undef UE_API

