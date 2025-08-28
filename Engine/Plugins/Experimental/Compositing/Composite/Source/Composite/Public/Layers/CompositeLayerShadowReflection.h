// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerBase.h"

#include "Engine/TextureRenderTarget2D.h"

#include "CompositeLayerShadowReflection.generated.h"

#define UE_API COMPOSITE_API

class AActor;

/* Automatic primitive configuration mode for registered primitives. */
UENUM(BlueprintType)
enum class ECompositeHiddenInSceneCaptureConfiguration : uint8
{
	None UMETA(ToolTip = "No primitive properties are updated"),
	Visible UMETA(ToolTip = "The following properties are set to false: bHiddenInSceneCapture, bAffectIndirectLightingWhileHidden & bCastHiddenShadow."),
	Hidden UMETA(ToolTip = "The following properties are set to true: bHiddenInSceneCapture, bAffectIndirectLightingWhileHidden & bCastHiddenShadow."),
};

/**
* Layer for shadow & reflection catching with two additional scene capture renders.
* Primitives are rendered in one scene capture but not the other. The division of both creates a multiplicative matte that can be applied onto the plate.
*/
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Shadow Reflection Catcher"))
class UCompositeLayerShadowReflection : public UCompositeLayerBase
{
	GENERATED_BODY()

public:
	/** Constructor. */
	UE_API UCompositeLayerShadowReflection(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor. */
	UE_API virtual ~UCompositeLayerShadowReflection();

	/** Set the enabled state. */
	UE_API virtual void SetEnabled(bool bInEnabled) override;

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	/** Getter function to override, returning pass layer proxies to be passed to the render thread. (Proxy objects should be allocated from the provided allocator.) */
	UE_API virtual bool GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

	/** Get reflection & shadow caster actors. */
	UFUNCTION(BlueprintGetter)
	UE_API const TArray<AActor*> GetActors() const;

	/** Set reflection & shadow caster actors. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetActors(TArray<AActor*> InActors);

	/**
	 * Depending on the configuration mode, we automatically enable or disable the following (primitive component) properties:
	 * 
	 * * bHiddenInSceneCapture
	 * * bAffectIndirectLightingWhileHidden
	 * * bCastHiddenShadow
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (DisplayAfter = "Actors", DisplayName = "Auto-Configure Actors"))
	ECompositeHiddenInSceneCaptureConfiguration AutoConfigureActors;

private:
	/** Convenience function to configure actor primitives. */
	void ConfigurePrimitivesForHiddenShadowReflectionCatching();

	/** List of reflection & shadow caster actors. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetActors, BlueprintSetter = SetActors, Category = "")
	TArray<TObjectPtr<AActor>> Actors;

	friend class FCompositeLayerShadowReflectionCustomization;
};

#undef UE_API

