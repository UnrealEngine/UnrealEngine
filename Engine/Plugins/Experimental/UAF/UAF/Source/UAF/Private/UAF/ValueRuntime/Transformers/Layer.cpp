// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Layer.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FLayer::TransformerName = TEXT("UAF::Transformers::Layer");

	void FLayer::Apply(
		const FAttributeValueTransformerMapPtr& TransformerMap,
		const FAttributeCollection& Base,
		const FAttributeCollection& Layer,
		float LayerWeight,
		FAttributeCollection& Output)
	{
		const bool bIsOutputBase = &Base == &Output;
		if (bIsOutputBase && !FAnimWeight::IsRelevant(LayerWeight))
		{
			// Our input base is our output and the layer is not relevant, nothing to do
			return;
		}

		// Allocator is irrelevant since it will remain empty
		FAttributeCollectionHeap EmptyCollection(Base.GetNamedSet());
		FLayer::Apply(TransformerMap, Base, Layer, EmptyCollection, LayerWeight, Output);
	}

	void FLayer::Apply(
		const FAttributeValueTransformerMapPtr& TransformerMap,
		const FAttributeCollection& Base,
		const FAttributeCollection& Layer,
		const FAttributeCollection& PerValueLayerWeights,
		float DefaultLayerWeight,
		FAttributeCollection& Output)
	{
		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		const float LayerWeight = FMath::Clamp(DefaultLayerWeight, 0.0f, 1.0f);

		FAttributeCollectionStack LayerCopy;
		const FAttributeCollection* LayerPtr = &Layer;

		const bool bIsOutputBase = &Base == &Output;
		bool bIsOutputLayer = &Layer == &Output;
		if (bIsOutputLayer)
		{
			// Our output is the layer, we can only modify it in place if it has the same set as our base
			if (Base.GetNamedSet() == Layer.GetNamedSet())
			{
				// We'll modify it in place
			}
			else
			{
				// Duplicate our layer
				LayerCopy = Layer;
				LayerPtr = &LayerCopy;
				bIsOutputLayer = false;
			}
		}

		UScriptStruct* FloatValueType = FFloatAnimationAttribute::StaticStruct();

		if (bIsOutputBase || bIsOutputLayer)
		{
			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = Output.GetAllocator();

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[&PerValueLayerWeights, LayerWeight, bIsOutputBase, FloatValueType, OutputAllocator](FRawTransformerFunc Transformer, FAttributeSetMap* BaseMap, FAttributeSetMap* LayerMap)
				{
					if (BaseMap == nullptr)
					{
						if (LayerMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// Base doesn't have a matching pair, there is nothing to layer on
						}
					}
					else
					{
						if (LayerMap == nullptr)
						{
							// Layer doesn't have a matching pair, there is nothing to layer with
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								if (LayerWeight >= 0.5f)
								{
									// Layer has more weight
									if (bIsOutputBase)
									{
										// Base is our output, copy it over
										LayerMap->CopyTo(*BaseMap);
									}
									else
									{
										// Layer is our output, nothing to do
									}
								}
								else
								{
									// Base has more weight
									if (bIsOutputBase)
									{
										// Base is our output, nothing to do
									}
									else
									{
										// Layer is our output, copy it over
										BaseMap->CopyTo(*LayerMap);
									}
								}
							}
							else
							{
								// Transform our matching pair in place
								FAttributeSetMap* OutputSetMap = bIsOutputBase ? BaseMap : LayerMap;

								// We cannot join our weights because their value type differs
								const FAttributeMappingKey MappingKey = BaseMap->GetMappingKey().To(FloatValueType);
								const FAttributeSetMap* PerValueWeightMap = PerValueLayerWeights.FindSetMap(MappingKey);

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(BaseMap, LayerMap, PerValueWeightMap, LayerWeight, OutputSetMap, nullptr);
							}
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				// Remove the const qualifier since we'll mutate one in place as our output
				const_cast<FAttributeCollection&>(Base).CreateSetMapIterator(),
				const_cast<FAttributeCollection&>(Layer).CreateSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[LayerWeight, bIsOutputBase, OutputAllocator](FRawTransformerFunc Transformer, FAttributeMap* BaseMap, FAttributeMap* LayerMap)
				{
					if (BaseMap == nullptr)
					{
						if (LayerMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// Base doesn't have a matching pair, there is nothing to layer on
						}
					}
					else
					{
						if (LayerMap == nullptr)
						{
							// Layer doesn't have a matching pair, there is nothing to layer with
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								if (LayerWeight >= 0.5f)
								{
									// B has more weight
									if (bIsOutputBase)
									{
										// A is our output, copy it over
										LayerMap->CopyTo(*BaseMap);
									}
									else
									{
										// B is our output, nothing to do
									}
								}
								else
								{
									// A has more weight
									if (bIsOutputBase)
									{
										// A is our output, nothing to do
									}
									else
									{
										// B is our output, copy it over
										BaseMap->CopyTo(*LayerMap);
									}
								}
							}
							else
							{
								// Transform our matching pair in a new map
								FAttributeMap* OutputMap = nullptr;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(BaseMap, LayerMap, LayerWeight, OutputMap, OutputAllocator);

								checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputMap->GetAllocator() == OutputAllocator, TEXT("Transformer function is responsible for allocating using the output allocator"));

								// Overwrite our old output
								OutputMap->MoveTo(bIsOutputBase ? *BaseMap : *LayerMap);

								// Destroy our temporary output map
								ReleaseAttributeMap(OutputMap);
							}
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				// Remove the const qualifier since we'll mutate one in place as our output
				const_cast<FAttributeCollection&>(Base).CreateMapIterator(),
				const_cast<FAttributeCollection&>(Layer).CreateMapIterator());
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			Output.Reset(Base.GetNamedSet());
			Output.SetValueSpace(Base.GetValueSpace());

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[&PerValueLayerWeights, LayerWeight, FloatValueType, &Output](FRawTransformerFunc Transformer, const FAttributeSetMap* BaseMap, const FAttributeSetMap* LayerMap)
				{
					if (BaseMap == nullptr)
					{
						if (LayerMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// This set map doesn't have a matching pair, duplicate it
							Output.AppendSetMap(LayerMap->Duplicate(Output.GetAllocator()));
						}
					}
					else
					{
						if (LayerMap == nullptr)
						{
							// This set map doesn't have a matching pair, duplicate it
							Output.AppendSetMap(BaseMap->Duplicate(Output.GetAllocator()));
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								FAttributeSetMap* SetMapCopy;
								if (LayerWeight >= 0.5f)
								{
									SetMapCopy = LayerMap->Duplicate(Output.GetAllocator());
								}
								else
								{
									SetMapCopy = BaseMap->Duplicate(Output.GetAllocator());
								}

								Output.AppendSetMap(SetMapCopy);
							}
							else
							{
								// Transform our matching pair
								FAttributeSetMap* OutputSetMap = nullptr;

								// We cannot join our weights because their value type differs
								const FAttributeMappingKey MappingKey = BaseMap->GetMappingKey().To(FloatValueType);
								const FAttributeSetMap* PerValueWeightMap = PerValueLayerWeights.FindSetMap(MappingKey);

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(BaseMap, LayerMap, PerValueWeightMap, LayerWeight, OutputSetMap, Output.GetAllocator());

								checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputSetMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								Output.AppendSetMap(OutputSetMap);
							}
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				Base.CreateConstSetMapIterator(),
				LayerPtr->CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[LayerWeight, &Output](FRawTransformerFunc Transformer, const FAttributeMap* BaseMap, const FAttributeMap* LayerMap)
				{
					if (BaseMap == nullptr)
					{
						if (LayerMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// This map doesn't have a matching pair, duplicate it
							Output.AppendMap(LayerMap->Duplicate(Output.GetAllocator()));
						}
					}
					else
					{
						if (LayerMap == nullptr)
						{
							// This map doesn't have a matching pair
							// Our output is A and thus already contains this
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								FAttributeMap* MapCopy;
								if (LayerWeight >= 0.5f)
								{
									MapCopy = LayerMap->Duplicate(Output.GetAllocator());
								}
								else
								{
									MapCopy = BaseMap->Duplicate(Output.GetAllocator());
								}

								Output.AppendMap(MapCopy);
							}
							else
							{
								// Transform our matching pair in place
								FAttributeMap* OutputMap = nullptr;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(BaseMap, LayerMap, LayerWeight, OutputMap, Output.GetAllocator());

								checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								Output.AppendMap(OutputMap);
							}
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				Base.CreateConstMapIterator(),
				LayerPtr->CreateConstMapIterator());
		}
	}

	namespace Private
	{
		void FLayer_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Layer, const FAttributeSetMap* PerValueWeights, float DefaultLayerWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Base->GetTypedSet(), Base->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(Base->Num() == OutputSetMap->Num());

			// Our per-value weights should have the same shape as our base
			check(PerValueWeights == nullptr || Base->GetTypedSet() == PerValueWeights->GetTypedSet());
			check(PerValueWeights == nullptr || Base->Num() == PerValueWeights->Num());

			const FAttributeTypedSetPtr& BaseTypedSet = Base->GetTypedSet();
			const FAttributeTypedSetPtr& LayerTypedSet = Layer->GetTypedSet();
			const FAttributeTypedSet* PerValueWeightTypedSet = PerValueWeights != nullptr ? PerValueWeights->GetTypedSet().GetReference() : nullptr;

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Base);
			const TAttributeSetMap<FBoneTransformAnimationAttribute>* LayerBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Layer);
			const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeightFloats = PerValueWeights != nullptr ? CastChecked<FFloatAnimationAttribute>(PerValueWeights) : nullptr;
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputSetMap);

			// Use an outer join over our base, layer, and weights
			// If a value is in the base but not the layer, use the base value
			// If a value is not in the base but in the layer, ignore it
			// If a value is in both, blend it
			//
			// Efficiency of an outer join wouldn't be great and would be difficult to port so ISPC
			// Instead we iterate over the base set and use the binding index to get layer values and weights

			const int32 NumBaseBones = BaseTypedSet->Num();
			for (FAttributeSetIndex BaseSetIndex(0); BaseSetIndex < NumBaseBones; ++BaseSetIndex)
			{
				const FAttributeBindingIndex BaseBindingIndex = BaseTypedSet->GetBindingIndex(BaseSetIndex);
				check(BaseBindingIndex.IsValid());

				FTransform Result = (*BaseBoneTransforms)[BaseSetIndex].Value;

				const FAttributeSetIndex LayerSetIndex = LayerTypedSet->GetIndex(BaseBindingIndex);
				if (LayerSetIndex.IsValid())
				{
					float ValueWeight = DefaultLayerWeight;
					if (PerValueWeightTypedSet != nullptr)
					{
						const FAttributeSetIndex PerWeightSetIndex = PerValueWeightTypedSet->GetIndex(BaseBindingIndex);
						if (PerWeightSetIndex.IsValid())
						{
							ValueWeight = (*PerValueWeightFloats)[PerWeightSetIndex].Value;
							ValueWeight = FMath::Clamp(ValueWeight, 0.0f, 1.0f);
						}
					}

					Result.BlendWith((*LayerBoneTransforms)[LayerSetIndex].Value, ValueWeight);
				}

				(*OutputBoneTransforms)[BaseSetIndex].Value = Result;
			}
		}

		void FLayer_BoneTransformAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Layer, float LayerWeight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FBoneTransformAnimationAttribute>* BaseBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Base);
			const TAttributeMap<FBoneTransformAnimationAttribute>* LayerBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Layer);

			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[LayerWeight, OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* BaseValue, const FBoneTransformAnimationAttribute* LayerValue)
				{
					// Mismatched pairs are ignored
					if (BaseValue != nullptr && LayerValue != nullptr)
					{
						FBoneTransformAnimationAttribute Output = *BaseValue;
						Output.Value.BlendWith(LayerValue->Value, LayerWeight);

						OutputBoneTransforms->Append(Name, Output);
					}
				},
				BaseBoneTransforms->CreateConstIterator(),
				LayerBoneTransforms->CreateConstIterator());

			OutputMap = OutputBoneTransforms;
		}

		void FLayer_FloatAttribute::TransformSetMap(const FAttributeSetMap* Base, const FAttributeSetMap* Layer, const FAttributeSetMap* PerValueWeights, float DefaultLayerWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(Base->GetTypedSet(), Base->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			// Our output should have the same shape as our base
			check(Base->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(Base->Num() == OutputSetMap->Num());

			// Our per-value weights should have the same shape as our base
			check(PerValueWeights == nullptr || Base->GetTypedSet() == PerValueWeights->GetTypedSet());
			check(PerValueWeights == nullptr || Base->Num() == PerValueWeights->Num());

			const FAttributeTypedSetPtr& BaseTypedSet = Base->GetTypedSet();
			const FAttributeTypedSetPtr& LayerTypedSet = Layer->GetTypedSet();
			const FAttributeTypedSet* PerValueWeightTypedSet = PerValueWeights != nullptr ? PerValueWeights->GetTypedSet().GetReference() : nullptr;

			const TAttributeSetMap<FFloatAnimationAttribute>* BaseFloats = CastChecked<FFloatAnimationAttribute>(Base);
			const TAttributeSetMap<FFloatAnimationAttribute>* LayerFloats = CastChecked<FFloatAnimationAttribute>(Layer);
			const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeightFloats = PerValueWeights != nullptr ? CastChecked<FFloatAnimationAttribute>(PerValueWeights) : nullptr;
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputSetMap);

			// Use an outer join over our base, layer, and weights
			// If a value is in the base but not the layer, use the base value
			// If a value is not in the base but in the layer, ignore it
			// If a value is in both, blend it
			//
			// Efficiency of an outer join wouldn't be great and would be difficult to port so ISPC
			// Instead we iterate over the base set and use the binding index to get layer values and weights

			const int32 NumBaseBones = BaseTypedSet->Num();
			for (FAttributeSetIndex BaseSetIndex(0); BaseSetIndex < NumBaseBones; ++BaseSetIndex)
			{
				const FAttributeBindingIndex BaseBindingIndex = BaseTypedSet->GetBindingIndex(BaseSetIndex);
				check(BaseBindingIndex.IsValid());

				float Result = (*BaseFloats)[BaseSetIndex].Value;

				const FAttributeSetIndex LayerSetIndex = LayerTypedSet->GetIndex(BaseBindingIndex);
				if (LayerSetIndex.IsValid())
				{
					float ValueWeight = DefaultLayerWeight;
					if (PerValueWeightTypedSet != nullptr)
					{
						const FAttributeSetIndex PerWeightSetIndex = PerValueWeightTypedSet->GetIndex(BaseBindingIndex);
						if (PerWeightSetIndex.IsValid())
						{
							ValueWeight = (*PerValueWeightFloats)[PerWeightSetIndex].Value;
							ValueWeight = FMath::Clamp(ValueWeight, 0.0f, 1.0f);
						}
					}

					const float LayerValue = (*LayerFloats)[LayerSetIndex].Value;
					Result = FMath::Lerp(Result, LayerValue, ValueWeight);
				}

				(*OutputFloats)[BaseSetIndex].Value = Result;
			}
		}

		void FLayer_FloatAttribute::TransformMap(const FAttributeMap* Base, const FAttributeMap* Layer, float LayerWeight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FFloatAnimationAttribute>* BaseFloats = CastChecked<FFloatAnimationAttribute>(Base);
			const TAttributeMap<FFloatAnimationAttribute>* LayerFloats = CastChecked<FFloatAnimationAttribute>(Layer);

			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[LayerWeight, OutputFloats](FName Name, const FFloatAnimationAttribute* BaseValue, const FFloatAnimationAttribute* LayerValue)
				{
					// Mismatched pairs are ignored
					if (BaseValue != nullptr && LayerValue != nullptr)
					{
						FFloatAnimationAttribute Output{ FMath::Lerp(BaseValue->Value, LayerValue->Value, LayerWeight) };
						OutputFloats->Append(Name, Output);
					}
				},
				BaseFloats->CreateConstIterator(),
				LayerFloats->CreateConstIterator());

			OutputMap = OutputFloats;
		}
	}
}
