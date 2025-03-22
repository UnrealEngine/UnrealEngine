// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "CompositeCorePassProxy.h"

#include "CompositeCorePassMergeProxy.generated.h"

UENUM()
enum class ECompositeCoreMergeOp : uint8
{
	Over,
	Add,
	Multiply,
	Divide,
};

namespace UE
{
	namespace CompositeCore
	{
		class COMPOSITECORE_API FMergePassProxy : public ICompositeCorePassProxy
		{
		public:
			/** Constructor. */
			FMergePassProxy(ECompositeCorePassInput Input0, ECompositeCorePassInput Input1);

			FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const override;

			/** Merge operation. */
			ECompositeCoreMergeOp MergeOp = ECompositeCoreMergeOp::Over;

			/* Unpremultiplication required for recovering opaque colors for the default over blend. */
			bool bUnpremulInput1 = true;

			/* Output is assumed to be scene color with inverted alpha. */
			bool bOutputSceneColor = true;
		};
	}
}
