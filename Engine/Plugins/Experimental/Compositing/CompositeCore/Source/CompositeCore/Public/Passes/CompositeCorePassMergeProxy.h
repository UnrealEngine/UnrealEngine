// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "CompositeCorePassProxy.h"

#include "CompositeCorePassMergeProxy.generated.h"

#define UE_API COMPOSITECORE_API

UENUM()
enum class ECompositeCoreMergeOp : uint8
{
	None,
	Over,
	Add,
	Subtract,
	Multiply,
	Divide,
	Min,
	Max,
	Screen,
	Overlay,
	Darken,
	Lighten,
	ColorDodge,
	ColorBurn,
	HardLight,
	SoftLight,
	Difference,
	Exclusion,
};

namespace UE
{
	namespace CompositeCore
	{
		/** Describe whether lens distortion is handled in the merge shader pass. */
		enum class ELensDistortionHandling : uint8
		{
			Disabled = 0u,
			Enabled = 1u
		};

		class FMergePassProxy : public FCompositeCorePassProxy
		{
		public:
			using FCompositeCorePassProxy::FCompositeCorePassProxy;

			/** Constructor */
			UE_API FMergePassProxy(FPassInputDeclArray InPassDeclaredInputs, ECompositeCoreMergeOp InMergeOp, const TCHAR* InParentName, ELensDistortionHandling bInUseLensDistortion = ELensDistortionHandling::Enabled);

			UE_API FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

			/** Merge operation. */
			ECompositeCoreMergeOp MergeOp = ECompositeCoreMergeOp::Over;

			/** Parent pass debug name. */
			const TCHAR* ParentName = TEXT("None");

			/** Flag to enable or disable application of engine-provided lens distortion LUTs, true by default. */
			ELensDistortionHandling bUseLensDistortion = ELensDistortionHandling::Enabled;
		};
	}
}

#undef UE_API
