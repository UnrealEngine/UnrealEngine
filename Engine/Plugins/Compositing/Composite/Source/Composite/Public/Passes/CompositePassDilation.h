// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBase.h"
#include "Passes/CompositeCorePassProxy.h"

#include "CompositePassDilation.generated.h"

#define UE_API COMPOSITE_API

/** Dilation mode type. */
UENUM(BlueprintType)
enum class ECompositeDilationMode : uint8
{
	Dilate,
	Erode,
};

/** Morphological dilation/erosion composite pass. */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Dilation Pass"))
class UCompositePassDilation : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassDilation(const FObjectInitializer& ObjectInitializer);

	/** Destructor */
	UE_API ~UCompositePassDilation();

	UE_API virtual bool GetIsActive() const override;

	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

public:
	/** Dilation mode: expand or shrink opaque regions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite")
	ECompositeDilationMode Mode;

	/** Size of the dilation/erosion in pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Composite", meta = (ClampMin = "1", UIMin = "1", UIMax = "20"))
	int32 Size = 1;

	/** Opacity threshold below which pixels are treated as fully transparent. In standard opacity space (0=transparent, 1=opaque). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float AlphaThreshold = 0.0001f;
};

#undef UE_API

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			using namespace CompositeCore;

			/** Render-thread proxy for the morphological dilation/erosion pass. */
			class FCompositePassDilationProxy : public FCompositeCorePassProxy
			{
			public:
				IMPLEMENT_COMPOSITE_PASS(FCompositePassDilationProxy);

				using FCompositeCorePassProxy::FCompositeCorePassProxy;

				/** Adds ceil(Size/2) RDG compute passes covering Size pixels of dilation or erosion and returns the result.
				 *  Each pass uses a DILATION_SIZE=2 kernel (2 pixels/dispatch) where possible, falling back to
				 *  DILATION_SIZE=1 for an odd remainder. Intermediate results ping-pong through internal textures. */
				FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

				/** Total pixel reach of the dilation/erosion (dispatched in greedy 2-pixel steps). */
				int32 Size = 1;
				/** When true, runs erosion (shrink opaque); when false, runs dilation (expand opaque). */
				bool bErode = false;
				/** Opacity threshold - pixels at or below this (in standard opacity space) are treated as fully transparent. */
				float AlphaThreshold = 0.0001f;
			};
		}
	}
}
