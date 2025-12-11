// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Accumulate.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FAccumulate::TransformerName = TEXT("UAF::Transformers::Accumulate");

	void FAccumulate::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& InputA, const FAttributeCollection& InputB, float WeightB, FAttributeCollection& Output)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(InputA.GetNamedSet() == InputB.GetNamedSet(), TEXT("Both input collections must use the same named set"));
		checkf(InputA.GetValueSpace() == InputB.GetValueSpace(), TEXT("Both input collections must have matching value spaces: [%s] != [%s]"), *InputA.GetValueSpace().ToString(), *InputB.GetValueSpace().ToString());

		const bool bIsOutputA = &InputA == &Output;
		if (bIsOutputA && !FAnimWeight::IsRelevant(WeightB))
		{
			// Our input A is our output and B is not relevant, nothing to do
			return;
		}

		// Allocator is irrelevant since it will remain empty
		FAttributeCollectionHeap EmptyCollection(InputA.GetNamedSet());
		FAccumulate::Apply(TransformerMap, InputA, InputB, EmptyCollection, WeightB, Output);
	}

	void FAccumulate::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& InputA, const FAttributeCollection& InputB, const FAttributeCollection& PerValueWeightsB, float DefaultWeightB, FAttributeCollection& Output)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(InputA.GetNamedSet() == InputB.GetNamedSet(), TEXT("Both input collections must use the same named set"));
		checkf(InputA.GetNamedSet() == PerValueWeightsB.GetNamedSet(), TEXT("Input and per-value weight collections must use the same named set"));
		checkf(InputA.GetValueSpace() == InputB.GetValueSpace(), TEXT("Both input collections must have matching value spaces: [%s] != [%s]"), *InputA.GetValueSpace().ToString(), *InputB.GetValueSpace().ToString());

		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		UScriptStruct* FloatValueType = FFloatAnimationAttribute::StaticStruct();

		const bool bIsOutputA = &InputA == &Output;
		const bool bIsOutputB = &InputB == &Output;
		if (bIsOutputA || bIsOutputB)
		{
			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = Output.GetAllocator();

			// Set maps
			{
				// Keep a list of set maps that needs to be appended to our output
				TArray<FAttributeSetMap*, TInlineAllocator<8>> PendingSetMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
					[&PerValueWeightsB, DefaultWeightB, bIsOutputA, FloatValueType, OutputAllocator, &PendingSetMaps](FRawTransformerFunc Transformer, FAttributeSetMap* SetMapA, FAttributeSetMap* SetMapB)
					{
						if (SetMapA == nullptr)
						{
							if (SetMapB == nullptr)
							{
								// No maps found for the transformer type
							}
							else
							{
								// A doesn't have a matching pair
								if (bIsOutputA)
								{
									// A is our output, duplicate it
									PendingSetMaps.Add(SetMapB->Duplicate(OutputAllocator));
								}
								else
								{
									// B is our output, nothing to do
								}
							}
						}
						else
						{
							if (SetMapB == nullptr)
							{
								// B doesn't have a matching pair
								if (bIsOutputA)
								{
									// A is our output, nothing to do
								}
								else
								{
									// B is our output, duplicate it
									PendingSetMaps.Add(SetMapA->Duplicate(OutputAllocator));
								}
							}
							else
							{
								if (Transformer == nullptr)
								{
									// No transformer was found for this value type, retain the one with the largest weight
									if (DefaultWeightB >= 0.5f)
									{
										// B has more weight
										if (bIsOutputA)
										{
											// A is our output, copy it over
											SetMapB->CopyTo(*SetMapA);
										}
										else
										{
											// B is our output, nothing to do
										}
									}
									else
									{
										// A has more weight
										if (bIsOutputA)
										{
											// A is our output, nothing to do
										}
										else
										{
											// B is our output, copy it over
											SetMapA->CopyTo(*SetMapB);
										}
									}
								}
								else
								{
									// Transform our matching pair in place
									FAttributeSetMap* OutputSetMap = bIsOutputA ? SetMapA : SetMapB;

									// We cannot join our weights because their value type differs
									const FAttributeMappingKey MappingKey = SetMapA->GetMappingKey().To(FloatValueType);
									const FAttributeSetMap* PerValueWeightMapB = PerValueWeightsB.FindSetMap(MappingKey);

									FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
									(*TypedTransformer)(SetMapA, SetMapB, PerValueWeightMapB, DefaultWeightB, OutputSetMap, nullptr);
								}
							}
						}
					},
					TransformerList->CreateSetMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FAttributeCollection&>(InputA).CreateSetMapIterator(),
					const_cast<FAttributeCollection&>(InputB).CreateSetMapIterator());

				// Append our pending entries
				for (FAttributeSetMap* SetMap : PendingSetMaps)
				{
					Output.AddSetMap(SetMap);
				}
			}

			// Name/value maps
			{
				// Keep a list of maps that needs to be appended to our output
				TArray<FAttributeMap*, TInlineAllocator<8>> PendingMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
					[DefaultWeightB, bIsOutputA, OutputAllocator, &PendingMaps](FRawTransformerFunc Transformer, FAttributeMap* MapA, FAttributeMap* MapB)
					{
						if (MapA == nullptr)
						{
							if (MapB == nullptr)
							{
								// No maps found for the transformer type
							}
							else
							{
								// A doesn't have a matching pair
								if (bIsOutputA)
								{
									// A is our output, duplicate it
									PendingMaps.Add(MapB->Duplicate(OutputAllocator));
								}
								else
								{
									// B is our output, nothing to do
								}
							}
						}
						else
						{
							if (MapB == nullptr)
							{
								// B doesn't have a matching pair
								if (bIsOutputA)
								{
									// A is our output, nothing to do
								}
								else
								{
									// B is our output, duplicate it
									PendingMaps.Add(MapA->Duplicate(OutputAllocator));
								}
							}
							else
							{
								if (Transformer == nullptr)
								{
									// No transformer was found for this value type, retain the one with the largest weight
									if (DefaultWeightB >= 0.5f)
									{
										// B has more weight
										if (bIsOutputA)
										{
											// A is our output, copy it over
											MapB->CopyTo(*MapA);
										}
										else
										{
											// B is our output, nothing to do
										}
									}
									else
									{
										// A has more weight
										if (bIsOutputA)
										{
											// A is our output, nothing to do
										}
										else
										{
											// B is our output, copy it over
											MapA->CopyTo(*MapB);
										}
									}
								}
								else
								{
									// Transform our matching pair in a new map
									FAttributeMap* OutputMap = nullptr;

									FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
									(*TypedTransformer)(MapA, MapB, DefaultWeightB, OutputMap, OutputAllocator);

									checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
									checkf(OutputMap->GetAllocator() == OutputAllocator, TEXT("Transformer function is responsible for allocating using the output allocator"));

									// Overwrite our old output
									OutputMap->MoveTo(bIsOutputA ? *MapA : *MapB);

									// Destroy our temporary output map
									ReleaseAttributeMap(OutputMap);
								}
							}
						}
					},
					TransformerList->CreateMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FAttributeCollection&>(InputA).CreateMapIterator(),
					const_cast<FAttributeCollection&>(InputB).CreateMapIterator());

				// Append our pending entries
				for (FAttributeMap* Map : PendingMaps)
				{
					Output.AddMap(Map);
				}
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			Output.Reset(InputA.GetNamedSet());
			Output.SetValueSpace(InputA.GetValueSpace());

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[&PerValueWeightsB, DefaultWeightB, FloatValueType, &Output](FRawTransformerFunc Transformer, const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB)
				{
					if (SetMapA == nullptr)
					{
						if (SetMapB == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// This set map doesn't have a matching pair, duplicate it
							Output.AppendSetMap(SetMapB->Duplicate(Output.GetAllocator()));
						}
					}
					else
					{
						if (SetMapB == nullptr)
						{
							// This set map doesn't have a matching pair, duplicate it
							Output.AppendSetMap(SetMapA->Duplicate(Output.GetAllocator()));
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								FAttributeSetMap* SetMapCopy;
								if (DefaultWeightB >= 0.5f)
								{
									SetMapCopy = SetMapB->Duplicate(Output.GetAllocator());
								}
								else
								{
									SetMapCopy = SetMapA->Duplicate(Output.GetAllocator());
								}

								Output.AppendSetMap(SetMapCopy);
							}
							else
							{
								// Transform our matching pair
								FAttributeSetMap* OutputSetMap = nullptr;

								// We cannot join our weights because their value type differs
								const FAttributeMappingKey MappingKey = SetMapA->GetMappingKey().To(FloatValueType);
								const FAttributeSetMap* PerValueWeightMapB = PerValueWeightsB.FindSetMap(MappingKey);

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(SetMapA, SetMapB, PerValueWeightMapB, DefaultWeightB, OutputSetMap, Output.GetAllocator());

								checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputSetMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								Output.AppendSetMap(OutputSetMap);
							}
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				InputA.CreateConstSetMapIterator(),
				InputB.CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[DefaultWeightB, &Output](FRawTransformerFunc Transformer, const FAttributeMap* MapA, const FAttributeMap* MapB)
				{
					if (MapA == nullptr)
					{
						if (MapB == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// This map doesn't have a matching pair, duplicate it
							Output.AppendMap(MapB->Duplicate(Output.GetAllocator()));
						}
					}
					else
					{
						if (MapB == nullptr)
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
								if (DefaultWeightB >= 0.5f)
								{
									MapCopy = MapB->Duplicate(Output.GetAllocator());
								}
								else
								{
									MapCopy = MapA->Duplicate(Output.GetAllocator());
								}

								Output.AppendMap(MapCopy);
							}
							else
							{
								// Transform our matching pair in place
								FAttributeMap* OutputMap = nullptr;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(MapA, MapB, DefaultWeightB, OutputMap, Output.GetAllocator());

								checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputMap->GetAllocator() == Output.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								Output.AppendMap(OutputMap);
							}
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				InputA.CreateConstMapIterator(),
				InputB.CreateConstMapIterator());
		}
	}

	namespace Private
	{
		void FAccumulate_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB, const FAttributeSetMap* PerValueWeightMapB, float DefaultWeightB, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			check(SetMapA->GetTypedSet() == SetMapB->GetTypedSet());
			check(SetMapA->Num() == SetMapB->Num());

			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(SetMapA->GetTypedSet(), SetMapA->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			check(SetMapA->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(SetMapA->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransformsA = CastChecked<FBoneTransformAnimationAttribute>(SetMapA);
			const TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransformsB = CastChecked<FBoneTransformAnimationAttribute>(SetMapB);
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputSetMap);

			const FBoneTransformAnimationAttribute* TransformPtrA = BoneTransformsA->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrB = BoneTransformsB->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrAEnd = TransformPtrA + BoneTransformsA->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeightsB = Cast<FFloatAnimationAttribute>(PerValueWeightMapB))
			{
				check(SetMapA->GetTypedSet() == PerValueWeightsB->GetTypedSet());
				check(SetMapA->Num() == PerValueWeightsB->Num());

				const FFloatAnimationAttribute* PerValueWeightsBPtr = PerValueWeightsB->GetData();

				while (TransformPtrA < TransformPtrAEnd)
				{
					FTransform Result = TransformPtrA->Value;
					Result.AccumulateWithShortestRotation(TransformPtrB->Value, ScalarRegister(PerValueWeightsBPtr->Value));

					OutputTransformPtr->Value = Result;

					TransformPtrA++;
					TransformPtrB++;
					PerValueWeightsBPtr++;
					OutputTransformPtr++;
				}
			}
			else
			{
				const ScalarRegister VDefaultWeightB(DefaultWeightB);

				while (TransformPtrA < TransformPtrAEnd)
				{
					FTransform Result = TransformPtrA->Value;
					Result.AccumulateWithShortestRotation(TransformPtrB->Value, VDefaultWeightB);

					OutputTransformPtr->Value = Result;

					TransformPtrA++;
					TransformPtrB++;
					OutputTransformPtr++;
				}
			}
		}

		void FAccumulate_BoneTransformAttribute::TransformMap(const FAttributeMap* MapA, const FAttributeMap* MapB, float WeightB, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransformsA = CastChecked<FBoneTransformAnimationAttribute>(MapA);
			const TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransformsB = CastChecked<FBoneTransformAnimationAttribute>(MapB);
			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			const ScalarRegister VWeightB(WeightB);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[VWeightB, OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* InputA, const FBoneTransformAnimationAttribute* InputB)
				{
					// Missing values are set to the identity
					const FTransform& ValueA = InputA != nullptr ? InputA->Value : FTransform::Identity;
					const FTransform& ValueB = InputB != nullptr ? InputB->Value : FTransform::Identity;

					FTransform Result = ValueA;
					Result.AccumulateWithShortestRotation(ValueB, VWeightB);

					OutputBoneTransforms->Append(Name, FBoneTransformAnimationAttribute{ Result });
				},
				BoneTransformsA->CreateConstIterator(),
				BoneTransformsB->CreateConstIterator());

			OutputMap = OutputBoneTransforms;
		}

		void FAccumulate_FloatAttribute::TransformSetMap(const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB, const FAttributeSetMap* PerValueWeightMapB, float DefaultWeightB, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			check(SetMapA->GetTypedSet() == SetMapB->GetTypedSet());
			check(SetMapA->Num() == SetMapB->Num());

			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(SetMapA->GetTypedSet(), SetMapA->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			check(SetMapA->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(SetMapA->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FFloatAnimationAttribute>* FloatsA = CastChecked<FFloatAnimationAttribute>(SetMapA);
			const TAttributeSetMap<FFloatAnimationAttribute>* FloatsB = CastChecked<FFloatAnimationAttribute>(SetMapB);
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputSetMap);

			const FFloatAnimationAttribute* FloatsPtrA = FloatsA->GetData();
			const FFloatAnimationAttribute* FloatsPtrB = FloatsB->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* FloatsPtrAEnd = FloatsPtrA + FloatsA->Num();

			if (const TAttributeSetMap<FFloatAnimationAttribute>* PerValueWeightsB = Cast<FFloatAnimationAttribute>(PerValueWeightMapB))
			{
				check(SetMapA->GetTypedSet() == PerValueWeightsB->GetTypedSet());
				check(SetMapA->Num() == PerValueWeightsB->Num());

				const FFloatAnimationAttribute* PerValueWeightsBPtr = PerValueWeightsB->GetData();

				while (FloatsPtrA < FloatsPtrAEnd)
				{
					OutputFloatsPtr->Value = FloatsPtrA->Value + (FloatsPtrB->Value * PerValueWeightsBPtr->Value);

					FloatsPtrA++;
					FloatsPtrB++;
					PerValueWeightsBPtr++;
					OutputFloatsPtr++;
				}
			}
			else
			{
				while (FloatsPtrA < FloatsPtrAEnd)
				{
					OutputFloatsPtr->Value = FloatsPtrA->Value + (FloatsPtrB->Value * DefaultWeightB);

					FloatsPtrA++;
					FloatsPtrB++;
					OutputFloatsPtr++;
				}
			}
		}

		void FAccumulate_FloatAttribute::TransformMap(const FAttributeMap* MapA, const FAttributeMap* MapB, float WeightB, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FFloatAnimationAttribute>* FloatsA = CastChecked<FFloatAnimationAttribute>(MapA);
			const TAttributeMap<FFloatAnimationAttribute>* FloatsB = CastChecked<FFloatAnimationAttribute>(MapB);
			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[&WeightB, OutputFloats](FName Name, const FFloatAnimationAttribute* InputA, const FFloatAnimationAttribute* InputB)
				{
					// Missing values are set to 0.0
					const float ValueA = InputA != nullptr ? InputA->Value : 0.0f;
					const float ValueB = InputB != nullptr ? InputB->Value : 0.0f;

					FFloatAnimationAttribute Output;
					Output.Value = ValueA + (ValueB * WeightB);

					OutputFloats->Append(Name, Output);
				},
				FloatsA->CreateConstIterator(),
				FloatsB->CreateConstIterator());

			OutputMap = OutputFloats;
		}
	}
}
