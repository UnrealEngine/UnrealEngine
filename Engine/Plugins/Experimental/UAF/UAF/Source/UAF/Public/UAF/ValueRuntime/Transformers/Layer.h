// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF::Transformers
{
	// Attribute value transformer to layer values
	struct FLayer final : public FAttributeValueTransformer
	{
		static UE_API FName TransformerName;

		// If the output buffer is nullptr, an allocator is provided and the implementation is responsible for allocating the output buffer and returning it
		// Note that the input/output buffers can be the same buffer
		// Per-value map is optional, when not present, the default weight should be used
		// Unbound values do not support per-value weights
		using FTransformSetMapFunc = void (*)(const FAttributeSetMap* Base, const FAttributeSetMap* Layer, const FAttributeSetMap* PerValueWeights, float DefaultLayerWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator);
		using FTransformMapFunc = void (*)(const FAttributeMap* Base, const FAttributeMap* Layer, float LayerWeight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator);

		// Layer values onto a base
		// Output = layer(Base, Layer, LayerWeight)
		// Output = ValueInLayer ? lerp(BaseValue, LayerValue, LayerWeight) : BaseValue
		// Layer values do not have to be present in the Base and extra values are dropped
		// This function supports outputting to either input
		static UE_API void Apply(
			const FAttributeValueTransformerMapPtr& TransformerMap,
			const FAttributeCollection& Base,
			const FAttributeCollection& Layer,
			float LayerWeight,
			FAttributeCollection& Output);

		// Layer values onto a base
		// Output = ValueInLayer ? lerp(BaseValue, LayerValue, HasLayerValueWeight ? LayerValueWeight : DefaultLayerWeight) : BaseValue
		// Layer values do not have to be present in the Base and extra values are dropped
		// This function supports outputting to either input
		static UE_API void Apply(
			const FAttributeValueTransformerMapPtr& TransformerMap,
			const FAttributeCollection& Base,
			const FAttributeCollection& Layer,
			const FAttributeCollection& PerValueLayerWeights,
			float DefaultLayerWeight,
			FAttributeCollection& Output);
	};

	//////////////////////////////////////////////////////////////////////////
	// Engine built-in value type specializations

	namespace Private
	{
		struct FLayer_BoneTransformAttribute
		{
			using TransformerType = FLayer;
			using ValueType = FBoneTransformAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Layer, const FAttributeSetMap* PerValueWeights, float DefaultLayerWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Layer, float LayerWeight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator);
		};

		struct FLayer_FloatAttribute
		{
			using TransformerType = FLayer;
			using ValueType = FFloatAnimationAttribute;

			static void TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Layer, const FAttributeSetMap* PerValueWeights, float DefaultLayerWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator);
			static void TransformMap(const FAttributeMap* Base, const FAttributeMap* Layer, float LayerWeight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator);
		};
	}
}

#undef UE_API
