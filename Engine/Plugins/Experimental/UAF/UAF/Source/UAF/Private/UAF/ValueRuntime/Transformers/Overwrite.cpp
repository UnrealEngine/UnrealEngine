// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Overwrite.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FOverwrite::TransformerName = TEXT("UAF::Transformers::Overwrite");

	void FOverwrite::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& Input, float Weight, FAttributeCollection& Output)
	{
		const bool bIsInputOutput = &Input == &Output;
		if (bIsInputOutput && FAnimWeight::IsFullWeight(Weight))
		{
			// Our input is our output and it has full weight, nothing to do
			return;
		}
		
		// Allocator is irrelevant since it will remain empty
		FAttributeCollectionHeap EmptyCollection(Input.GetNamedSet());
		FOverwrite::Apply(TransformerMap, Input, EmptyCollection, Weight, Output);
	}

	void FOverwrite::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& Input, const FAttributeCollection& PerValueWeights, float DefaultWeight, FAttributeCollection& Output)
	{
		checkf(Input.GetNamedSet() == PerValueWeights.GetNamedSet(), TEXT("Input and per-value weight collections must use the same named set"));

		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		UScriptStruct* FloatValueType = FFloatAnimationAttribute::StaticStruct();

		const bool bIsInputOutput = &Input == &Output;
		if (bIsInputOutput)
		{
			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = Output.GetAllocator();

			// Set maps
			{
				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
					[&PerValueWeights, DefaultWeight, FloatValueType, OutputAllocator](FRawTransformerFunc Transformer, FAttributeSetMap* InputSetMap)
					{
						if (InputSetMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain it as-is
							}
							else
							{
								// Transform our input in place
								FAttributeSetMap* OutputSetMap = InputSetMap;

								// We cannot join our weights because their value type differs
								const FAttributeMappingKey MappingKey = InputSetMap->GetMappingKey().To(FloatValueType);
								const FAttributeSetMap* PerValueWeightMap = PerValueWeights.FindSetMap(MappingKey);

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(InputSetMap, PerValueWeightMap, DefaultWeight, OutputSetMap, nullptr);
							}
						}
					},
					TransformerList->CreateSetMapTransformerIterator(),
					// Our input is our output
					Output.CreateSetMapIterator());
			}

			// Name/value maps
			{
				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
					[DefaultWeight, OutputAllocator](FRawTransformerFunc Transformer, FAttributeMap* InputMap)
					{
						if (InputMap == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain it as-is
							}
							else
							{
								// Transform our input in place
								FAttributeMap* OutputMap = InputMap;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(InputMap, DefaultWeight, OutputMap, nullptr);
							}
						}
					},
					TransformerList->CreateMapTransformerIterator(),
					// Our input is our output
					Output.CreateMapIterator());
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			Output.Reset(Input.GetNamedSet());
			Output.SetValueSpace(Input.GetValueSpace());

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[&PerValueWeights, DefaultWeight, FloatValueType, &Output](FRawTransformerFunc Transformer, const FAttributeSetMap* InputSetMap)
				{
					if (InputSetMap == nullptr)
					{
						// No maps found for the transformer type
					}
					else
					{
						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain it as-is
							Output.AppendSetMap(InputSetMap->Duplicate(Output.GetAllocator()));
						}
						else
						{
							// Transform our matching pair
							FAttributeSetMap* OutputSetMap = nullptr;

							// We cannot join our weights because their value type differs
							const FAttributeMappingKey MappingKey = InputSetMap->GetMappingKey().To(FloatValueType);
							const FAttributeSetMap* PerValueWeightMap = PerValueWeights.FindSetMap(MappingKey);

							FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
							(*TypedTransformer)(InputSetMap, PerValueWeightMap, DefaultWeight, OutputSetMap, Output.GetAllocator());

							checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
							checkf(OutputSetMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
							Output.AppendSetMap(OutputSetMap);
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				Input.CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[DefaultWeight, &Output](FRawTransformerFunc Transformer, const FAttributeMap* InputMap)
				{
					if (InputMap == nullptr)
					{
						// No maps found for the transformer type
					}
					else
					{
						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain it as-is
							Output.AppendMap(InputMap->Duplicate(Output.GetAllocator()));
						}
						else
						{
							// Transform our matching pair
							FAttributeMap* OutputMap = nullptr;

							FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
							(*TypedTransformer)(InputMap, DefaultWeight, OutputMap, Output.GetAllocator());

							checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
							checkf(OutputMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
							Output.AppendMap(OutputMap);
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				Input.CreateConstMapIterator());
		}
	}

	namespace Private
	{
		void FOverwrite_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* InputSetMap, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(InputSetMap->GetTypedSet(), InputSetMap->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			check(InputSetMap->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(InputSetMap->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(InputSetMap);
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputSetMap);

			const FBoneTransformAnimationAttribute* InputTransformPtr = InputBoneTransforms->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* InputTransformPtrEnd = InputTransformPtr + InputBoneTransforms->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeights = Cast<FFloatAnimationAttribute>(PerValueWeightMap))
			{
				check(InputSetMap->GetTypedSet() == PerValueWeights->GetTypedSet());
				check(InputSetMap->Num() == PerValueWeights->Num());

				const FFloatAnimationAttribute* PerValueWeightsPtr = PerValueWeights->GetData();

				while (InputTransformPtr < InputTransformPtrEnd)
				{
					OutputTransformPtr->Value = InputTransformPtr->Value * ScalarRegister(PerValueWeightsPtr->Value);

					InputTransformPtr++;
					PerValueWeightsPtr++;
					OutputTransformPtr++;
				}
			}
			else
			{
				const ScalarRegister VDefaultWeight(DefaultWeight);

				while (InputTransformPtr < InputTransformPtrEnd)
				{
					OutputTransformPtr->Value = InputTransformPtr->Value * VDefaultWeight;

					InputTransformPtr++;
					OutputTransformPtr++;
				}
			}
		}

		void FOverwrite_BoneTransformAttribute::TransformMap(const FAttributeMap* InputMap, float Weight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			const bool bAllocateOutput = OutputMap == nullptr;
			if (bAllocateOutput)
			{
				OutputMap = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);
			}

			const TAttributeMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(InputMap);
			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputMap);

			const ScalarRegister VWeight(Weight);

			if (bAllocateOutput)
			{
				// We allocated a new output, append to it
				for (auto It = InputBoneTransforms->CreateConstIterator(); It; ++It)
				{
					FBoneTransformAnimationAttribute Output{ It.GetValue()->Value * VWeight };
					OutputBoneTransforms->Append(It.GetName(), Output);
				}
			}
			else
			{
				// We overwrite in place
				check(InputBoneTransforms == OutputBoneTransforms);

				for (auto It = OutputBoneTransforms->CreateIterator(); It; ++It)
				{
					It.GetValue()->Value *= VWeight;
				}
			}
		}

		void FOverwrite_FloatAttribute::TransformSetMap(const FAttributeSetMap* InputSetMap, const FAttributeSetMap* PerValueWeightMap, float DefaultWeight, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(InputSetMap->GetTypedSet(), InputSetMap->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			check(InputSetMap->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(InputSetMap->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(InputSetMap);
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputSetMap);

			const FFloatAnimationAttribute* FloatsPtr = InputFloats->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* FloatsPtrEnd = FloatsPtr + InputFloats->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeights = Cast<FFloatAnimationAttribute>(PerValueWeightMap))
			{
				check(InputSetMap->GetTypedSet() == PerValueWeights->GetTypedSet());
				check(InputSetMap->Num() == PerValueWeights->Num());

				const FFloatAnimationAttribute* PerValueWeightsPtr = PerValueWeights->GetData();

				while (FloatsPtr < FloatsPtrEnd)
				{
					OutputFloatsPtr->Value = FloatsPtr->Value * PerValueWeightsPtr->Value;

					FloatsPtr++;
					PerValueWeightsPtr++;
					OutputFloatsPtr++;
				}
			}
			else
			{
				while (FloatsPtr < FloatsPtrEnd)
				{
					OutputFloatsPtr->Value = FloatsPtr->Value * DefaultWeight;

					FloatsPtr++;
					OutputFloatsPtr++;
				}
			}
		}

		void FOverwrite_FloatAttribute::TransformMap(const FAttributeMap* InputMap, float Weight, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			const bool bAllocateOutput = OutputMap == nullptr;
			if (bAllocateOutput)
			{
				OutputMap = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);
			}

			const TAttributeMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(InputMap);
			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputMap);

			if (bAllocateOutput)
			{
				// We allocated a new output, append to it
				for (auto It = InputFloats->CreateConstIterator(); It; ++It)
				{
					FFloatAnimationAttribute Output{ It.GetValue()->Value * Weight };
					OutputFloats->Append(It.GetName(), Output);
				}
			}
			else
			{
				// We overwrite in place
				check(InputFloats == OutputFloats);

				for (auto It = OutputFloats->CreateIterator(); It; ++It)
				{
					It.GetValue()->Value *= Weight;
				}
			}
		}
	}
}
