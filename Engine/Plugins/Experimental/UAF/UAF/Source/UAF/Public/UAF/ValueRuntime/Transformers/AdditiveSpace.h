// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to create additive values
	struct FMakeAdditiveSpace final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		// If the output buffer is nullptr, an allocator is provided and the implementation is responsible for allocating the output buffer and returning it
		// If the base map is missing, transformers should use a default value
		using FTransformSetMapFunc = void (*)(const FAttributeSetMap* Base, const FAttributeSetMap* Input, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
		using FTransformMapFunc = void (*)(const FAttributeMap* Base, const FAttributeMap* Input, FAttributeMap*& Output, FReallocFun OutputAllocator);

		// Creates a new additive collection by subtracting the base from the specified Input
		static UE_API void Apply(
			const FAttributeValueTransformerMapPtr& TransformerMap,
			const FAttributeCollection& Base,
			const FAttributeCollection& Input,
			FAttributeCollection& AdditiveOutput);
	};

	// Attribute value transformer to apply additive values onto a base
	struct FApplyAdditiveSpace final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		// If the output buffer is nullptr, an allocator is provided and the implementation is responsible for allocating the output buffer and returning it
		// If the base map is missing, transformers should use a default value
		// Per-value map is optional, when not present, the default weight should be used
		// Unbound values do not support per-value weights
		using FTransformSetMapFunc = void (*)(const FAttributeSetMap* Base, const FAttributeSetMap* Additive, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
		using FTransformMapFunc = void (*)(const FAttributeMap* Base, const FAttributeMap* Additive, float AdditiveWeight, FAttributeMap*& Output, FReallocFun OutputAllocator);

		// Applies an additive collection onto a base by adding it
		// Output = Base + Lerp(Identity, Additive, Weight)
		// This function supports outputting to either input
		static UE_API void Apply(
			const FAttributeValueTransformerMapPtr& TransformerMap,
			const FAttributeCollection& Base,
			const FAttributeCollection& Additive,
			float AdditiveWeight,
			FAttributeCollection& Output);

		// Applies an additive collection onto a base by adding it using per value weights (must be of type FFloatAnimationAttribute)
		// If a weight isn't specified, the default weight will be used
		// Output = Base + Lerp(Identity, Additive, HasValueWeight ? ValueWeight : DefaultWeight)
		// This function supports outputting to either input
		static UE_API void Apply(
			const FAttributeValueTransformerMapPtr& TransformerMap,
			const FAttributeCollection& Base,
			const FAttributeCollection& Additive,
			const FAttributeCollection& PerValueWeights,
			float DefaultWeight,
			FAttributeCollection& Output);
	};

	//////////////////////////////////////////////////////////////////////////
	// Engine built-in value type specializations

	namespace Private
	{
		struct FMakeAdditiveSpace_BoneTransformAttribute
		{
			using TransformerType = FMakeAdditiveSpace;
			using ValueType = FBoneTransformAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Input, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Input, FAttributeMap*& Output, FReallocFun OutputAllocator);
		};

		struct FMakeAdditiveSpace_FloatAttribute
		{
			using TransformerType = FMakeAdditiveSpace;
			using ValueType = FFloatAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Input, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Input, FAttributeMap*& Output, FReallocFun OutputAllocator);
		};

		struct FApplyAdditiveSpace_BoneTransformAttribute
		{
			using TransformerType = FApplyAdditiveSpace;
			using ValueType = FBoneTransformAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Additive, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Additive, float AdditiveWeight, FAttributeMap*& Output, FReallocFun OutputAllocator);
		};

		struct FApplyAdditiveSpace_FloatAttribute
		{
			using TransformerType = FApplyAdditiveSpace;
			using ValueType = FFloatAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Additive, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& Output, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Additive, float AdditiveWeight, FAttributeMap*& Output, FReallocFun OutputAllocator);
		};
	}
}

#undef UE_API
