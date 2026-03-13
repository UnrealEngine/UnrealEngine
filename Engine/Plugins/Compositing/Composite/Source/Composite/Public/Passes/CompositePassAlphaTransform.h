// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"
#include "Passes/CompositeCorePassProxy.h"

#include "CompositePassAlphaTransform.generated.h"

#define UE_API COMPOSITE_API

/** Alpha premultiplication operation type. */
UENUM(BlueprintType)
enum class ECompositeAlphaPremultiplication : uint8
{
	None,
	Premultiply,
	Unpremultiply,
};

UENUM(BlueprintType)
enum class ECompositeAlphaOverride : uint8
{
	None,
	Zero,
	One,
};

/** Alpha transform pass. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Alpha Transform Pass"))
class UCompositePassAlphaTransform : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassAlphaTransform(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor */
	UE_API ~UCompositePassAlphaTransform();

	UE_API virtual bool GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

public:
	/** Alpha premultiplication operation. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite")
	ECompositeAlphaPremultiplication PremultOp;

	/** Fade the alpha from 0 to 1. Assumes pre-multiplied alpha, so both RGB and A are scaled together. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Fade = 1.0f;

	UPROPERTY()
	ECompositeAlphaOverride OverrideOutputAlpha;
};

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			using namespace CompositeCore;

			class FAlphaTransformPassProxy : public FCompositeCorePassProxy
			{
			public:
				IMPLEMENT_COMPOSITE_PASS(FAlphaTransformPassProxy);

				using FCompositeCorePassProxy::FCompositeCorePassProxy;

				FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

				ECompositeAlphaPremultiplication PremultOp = ECompositeAlphaPremultiplication::None;
				float Fade = 1.0f;
				ECompositeAlphaOverride OverrideOutputAlpha = ECompositeAlphaOverride::None;
			};
		}
	}
}

#undef UE_API

