// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to interpolate values
	// Make sure to also implement variations for Overwrite and Accumulate
	struct FInterpolate final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		using FTransformFunc = void (*)(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);

		// Interpolate attribute values
		// lerp(A, B, Alpha) -> A = (A * (1.0 - Alpha)) + (B * Alpha)
		static UE_API void Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& CollectionA, const FAttributeCollection& CollectionB, float Alpha);
	};

	//////////////////////////////////////////////////////////////////////////
	// Specific attribute value type specializations

	struct FInterpolate_BoneTransformAttribute
	{
		using TransformerType = FInterpolate;
		using ValueType = FBoneTransformAnimationAttribute;

		static void Transform(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);
	};
}

#undef UE_API
