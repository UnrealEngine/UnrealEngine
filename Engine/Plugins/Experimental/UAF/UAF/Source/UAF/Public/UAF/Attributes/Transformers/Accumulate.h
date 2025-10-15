// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to accumulate values
	// Accumulate is the repeating step within an N-step interpolation: Overwrite, Accumulate0, Accumulate1, ...
	// Make sure to also implement variations for Overwrite and Interpolate
	struct FAccumulate final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		using FTransformFunc = void (*)(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);

		// Accumulate attribute values
		// accumulate(A, B, Alpha) -> A += (B * Alpha)
		static UE_API void Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& CollectionA, const FAttributeCollection& CollectionB, float Alpha);
	};

	//////////////////////////////////////////////////////////////////////////
	// Specific attribute value type specializations

	struct FAccumulate_BoneTransformAttribute
	{
		using TransformerType = FAccumulate;
		using ValueType = FBoneTransformAnimationAttribute;

		static void Transform(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);
	};
}

#undef UE_API
