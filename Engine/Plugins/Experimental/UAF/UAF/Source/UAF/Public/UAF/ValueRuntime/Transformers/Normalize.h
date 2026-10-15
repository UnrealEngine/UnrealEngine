// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/Transformers/Transformer.h"

// We validate mapped values in development and debug builds
#define UE_UAF_VALIDATE_MAPPED_VALUES !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to normalize rotations (and other like values)
	// In development and debug builds, it also checks for NaN/Inf values
	struct FNormalize final : public FValueTransformer
	{
		static UE_API FName TransformerName;

		using FTransformBoundValueMapFunc = void (*)(FBoundValueMap* Map);
		using FTransformUnboundValueMapFunc = void (*)(FUnboundValueMap* Map);

		// Normalize attribute values in place, and check for NaN/Inf values in development and debug builds
		static UE_API void Apply(const FValueTransformerMapPtr& TransformerMap, FValueBundle& Collection);
	};

	//////////////////////////////////////////////////////////////////////////
	// Engine built-in value type specializations

	namespace Private
	{
		// Normalize bone transforms (and ensure they are finite)
		struct FNormalize_BoneTransformAttribute
		{
			using TransformerType = FNormalize;
			using ValueType = FBoneTransformAnimationAttribute;

			static void TransformBoundValueMap(FBoundValueMap* Map);
			static void TransformUnboundValueMap(FUnboundValueMap* Map);
		};

#if UE_UAF_VALIDATE_MAPPED_VALUES
		// Ensure values are not NaN (but Inf is valid)
		struct FNormalize_FloatAttribute
		{
			using TransformerType = FNormalize;
			using ValueType = FFloatAnimationAttribute;

			static void TransformBoundValueMap(FBoundValueMap* Map);
			static void TransformUnboundValueMap(FUnboundValueMap* Map);
		};
#endif

		struct FNormalize_TransformAttribute
		{
			using TransformerType = FNormalize;
			using ValueType = FTransformAnimationAttribute;

			static void TransformBoundValueMap(FBoundValueMap* Map);
			static void TransformUnboundValueMap(FUnboundValueMap* Map);
		};

		struct FNormalize_QuaternionAttribute
		{
			using TransformerType = FNormalize;
			using ValueType = FQuaternionAnimationAttribute;

			static void TransformBoundValueMap(FBoundValueMap* Map);
			static void TransformUnboundValueMap(FUnboundValueMap* Map);
		};
	}
}

#undef UE_API
