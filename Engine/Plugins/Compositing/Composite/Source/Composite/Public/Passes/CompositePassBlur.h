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

/**
 * Applies a blur to the layer input.
 * Currently supports Gaussian blur with a configurable radius.
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Blur"))
class UCompositePassBlur : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassBlur(const FObjectInitializer& ObjectInitializer);

	/** Destructor */
	UE_API ~UCompositePassBlur();

	UE_API virtual bool GetIsActive() const override;

	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

public:
    /** Blur pass method. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite")
    ECompositePassBlurMethod Method;

	/** Size of the blur in pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (ClampMin = "1", UIMin = "1", UIMax = "64"))
	int32 Radius = 1;

	/** Only blur the alpha channel, leaving RGB unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", AdvancedDisplay)
	bool bAlphaOnly = false;
};

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			using namespace CompositeCore;

			/** Render-thread proxy for the Gaussian blur pass. Runs a separable horizontal + vertical convolution over the input. */
			class FCompositePassBlurProxy : public FCompositeCorePassProxy
			{
			public:
				IMPLEMENT_COMPOSITE_PASS(FCompositePassBlurProxy);

				using FCompositeCorePassProxy::FCompositeCorePassProxy;

				/** Adds the Gaussian blur RDG passes (horizontal then vertical) and returns the blurred output. */
				FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

				/** Blur kernel half-width in pixels; larger values produce a softer result. */
				int32 Radius    = 1;
				/** When true, only the alpha channel is blurred; RGB is passed through unchanged. */
				bool bAlphaOnly = false;
			};
		}
	}
}

#undef UE_API
