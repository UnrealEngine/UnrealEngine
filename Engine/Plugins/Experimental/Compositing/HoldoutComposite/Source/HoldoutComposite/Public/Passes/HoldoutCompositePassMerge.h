// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "HoldoutCompositePassBase.h"

#include "HoldoutCompositePassMerge.generated.h"

UENUM()
enum class EHoldoutCompositePassMergeOp : uint8
{
	Over,
	Add,
	Multiply,
	Divide,
};

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			class FHoldoutCompositePassMergeProxy : public IHoldoutCompositePassProxy
			{
			public:
				/** Constructor. */
				FHoldoutCompositePassMergeProxy(EHoldoutCompositePassInput Input0, EHoldoutCompositePassInput Input1);

				FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const override;

				/** Merge operation. */
				EHoldoutCompositePassMergeOp MergeOp = EHoldoutCompositePassMergeOp::Over;

				/* Unpremultiplication required for recovering opaque colors for the default over blend. */
				bool bUnpremulInput1 = true;

				/* Output is assumed to be scene color with inverted alpha. */
				bool bOutputSceneColor = true;
			};
		}
	}
}

/* Pass to merge Input0 with Input1. */
UCLASS(BlueprintType, Blueprintable, editinlinenew, CollapseCategories, meta = (DisplayName = "Merge Pass"))
class HOLDOUTCOMPOSITE_API UHoldoutCompositePassMerge : public UHoldoutCompositePassBase
{
	GENERATED_BODY()

public:
	/* Constructor */
	UHoldoutCompositePassMerge(const FObjectInitializer& ObjectInitializer);
	/* Destructor */
	~UHoldoutCompositePassMerge();

	/* Second pass input type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (DisplayAfter = "Input0", GetRestrictedEnumValues = "GetRestrictedInputs"))
	EHoldoutCompositePassInput Input1 = EHoldoutCompositePassInput::CompositeRenderPass;

	/* Merge operation applied on Input0 with Input1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	EHoldoutCompositePassMergeOp MergeOp = EHoldoutCompositePassMergeOp::Over;

	/* Unpremultiplication required for recovering opaque colors for the default over blend. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "")
	bool bUnpremulInput1 = true;

	virtual bool GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const override;
};

