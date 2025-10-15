// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to sanitize values
	// This can be used to normalize rotations and other like values as well as check for NaN/Inf values
	struct FSanitize final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		using FTransformFunc = void (*)(UE::UAF::FAttributeSetMap* SetMap);

		// Sanitize attribute values
		// This can be used to normalize rotations and other like values as well as check for NaN/Inf values
		static UE_API void Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& Collection);
	};

	//////////////////////////////////////////////////////////////////////////
	// Specific attribute value type specializations

	// Sanitize bone transforms (normalize rotation, ensure finite)
	struct FSanitize_BoneTransformAttribute
	{
		using TransformerType = FSanitize;
		using ValueType = FBoneTransformAnimationAttribute;

		static void Transform(UE::UAF::FAttributeSetMap* SetMap);
	};
}

#undef UE_API
