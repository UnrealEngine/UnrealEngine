// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to overwrite values
	// Accumulate is the initial step within an N-step interpolation: Overwrite, Accumulate0, Accumulate1, ...
	// Make sure to also implement variations for Accumulate and Interpolate
	struct FOverwrite final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		using FTransformFunc = void (*)(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);

		// Overwrite attribute values
		// overwrite(A, B, Alpha) -> A = (B * Alpha)
		static UE_API void Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& CollectionA, const FAttributeCollection& CollectionB, float Alpha);
	};

	//////////////////////////////////////////////////////////////////////////
	// Specific attribute value type specializations

	struct FOverwrite_BoneTransformAttribute
	{
		using TransformerType = FOverwrite;
		using ValueType = FBoneTransformAnimationAttribute;

		static void Transform(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha);
	};
}

#undef UE_API
