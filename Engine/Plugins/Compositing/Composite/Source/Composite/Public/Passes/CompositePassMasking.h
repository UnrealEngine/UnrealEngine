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
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta=(DisplayName="Masking"))
class UCompositePassMasking : public UCompositePassBase
{
	GENERATED_BODY()

public:
	/** Constructor */
	UE_API UCompositePassMasking(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor */
	UE_API ~UCompositePassMasking();

	UE_API virtual bool GetIsActive() const override;

	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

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

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			using namespace CompositeCore;

			/** Render-thread proxy for the alpha masking pass. Takes two inputs: [0] main, [1] mask. */
			class FMaskingPassProxy : public FCompositeCorePassProxy
			{
			public:
				IMPLEMENT_COMPOSITE_PASS(FMaskingPassProxy);

				using FCompositeCorePassProxy::FCompositeCorePassProxy;

				/** Adds the masking RDG pass; multiplies the main input's alpha by the chosen mask channel and returns the masked output. */
				FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

				/** Index of the mask texture channel to read (0=R, 1=G, 2=B, 3=A). */
				uint32 MaskSourceChannel = 0;
				/** When true, RGB is divided by alpha before masking and multiplied back after, preserving straight-alpha color values. */
				bool   bUnpremult = true;
				/** When true, the mask value is inverted (1 − mask) before it is applied. */
				bool   bInvert    = false;
			};
		}
	}
}

#undef UE_API

