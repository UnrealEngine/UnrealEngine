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

	/** Invert the source alpha, for instance if it comes from a scene capture render. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite", AdvancedDisplay)
	bool bInvertSourceAlpha;

	/** Output alpha is forced to 1.0, primarily used for correct blending with composite mesh holdouts. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Interp, Category = "Composite", AdvancedDisplay)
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
				bool bInvertSourceAlpha = false;
				ECompositeAlphaOverride OverrideOutputAlpha = ECompositeAlphaOverride::None;
			};
		}
	}
}

#undef UE_API

