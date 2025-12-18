// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Accumulate.h"

#include "UAF/ValueRuntime/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FAccumulate::TransformerName = TEXT("UAF::Transformers::Accumulate");

	void FAccumulate::Apply(const FValueTransformerMapPtr& TransformerMap, const FValueBundle& InputA, const FValueBundle& InputB, float WeightB, FValueBundle& Output)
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
		FValueBundleHeap EmptyCollection(InputA.GetNamedSet());
		FAccumulate::Apply(TransformerMap, InputA, InputB, EmptyCollection, WeightB, Output);
	}

	void FAccumulate::Apply(const FValueTransformerMapPtr& TransformerMap, const FValueBundle& InputA, const FValueBundle& InputB, const FValueBundle& PerValueWeightsB, float DefaultWeightB, FValueBundle& Output)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(InputA.GetNamedSet() == InputB.GetNamedSet(), TEXT("Both input collections must use the same named set"));
		checkf(InputA.GetNamedSet() == PerValueWeightsB.GetNamedSet(), TEXT("Input and per-value weight collections must use the same named set"));
		checkf(InputA.GetValueSpace() == InputB.GetValueSpace(), TEXT("Both input collections must have matching value spaces: [%s] != [%s]"), *InputA.GetValueSpace().ToString(), *InputB.GetValueSpace().ToString());

		const FValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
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

			// Bound value maps
			{
				const FBoundMapCollection& PerValueWeightBMaps = PerValueWeightsB.GetBoundValueMaps();

				// Keep a list of bound value maps that needs to be appended to our output
				TArray<FBoundValueMap*, TInlineAllocator<8>> PendingMaps;

				OuterJoinBy(
					FValueTransformerListWithBoundMapCollectionJoinOp(),
					[&PerValueWeightBMaps, DefaultWeightB, bIsOutputA, FloatValueType, OutputAllocator, &PendingMaps](FRawTransformerFunc Transformer, FBoundValueMap* MapA, FBoundValueMap* MapB)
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
									// Transform our matching pair in place
									FBoundValueMap* OutputMap = bIsOutputA ? MapA : MapB;

									// We cannot join our weights because their value type differs
									const FAttributeMappingKey MappingKey = MapA->GetMappingKey().To(FloatValueType);
									const FBoundValueMap* PerValueWeightMapB = PerValueWeightBMaps.Find(MappingKey);

									FTransformBoundValueMapFunc TypedTransformer = reinterpret_cast<FTransformBoundValueMapFunc>(Transformer);
									(*TypedTransformer)(MapA, MapB, PerValueWeightMapB, DefaultWeightB, OutputMap, nullptr);
								}
							}
						}
					},
					TransformerList->CreateBoundValueMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FValueBundle&>(InputA).GetBoundValueMaps().CreateIterator(),
					const_cast<FValueBundle&>(InputB).GetBoundValueMaps().CreateIterator());

				// Append our pending entries
				FBoundMapCollection& OutputMaps = Output.GetBoundValueMaps();
				for (FBoundValueMap* Map : PendingMaps)
				{
					OutputMaps.Add(Map);
				}
			}

			// Name/value maps
			{
				// Keep a list of maps that needs to be appended to our output
				TArray<FUnboundValueMap*, TInlineAllocator<8>> PendingMaps;

				OuterJoinBy(
					FValueTransformerListWithUnboundMapCollectionJoinOp(),
					[DefaultWeightB, bIsOutputA, OutputAllocator, &PendingMaps](FRawTransformerFunc Transformer, FUnboundValueMap* MapA, FUnboundValueMap* MapB)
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
									FUnboundValueMap* OutputMap = nullptr;

									FTransformUnboundValueMapFunc TypedTransformer = reinterpret_cast<FTransformUnboundValueMapFunc>(Transformer);
									(*TypedTransformer)(MapA, MapB, DefaultWeightB, OutputMap, OutputAllocator);

									checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
									checkf(OutputMap->GetAllocator() == OutputAllocator, TEXT("Transformer function is responsible for allocating using the output allocator"));

									// Overwrite our old output
									OutputMap->MoveTo(bIsOutputA ? *MapA : *MapB);

									// Destroy our temporary output map
									ReleaseUnboundValueMap(OutputMap);
								}
							}
						}
					},
					TransformerList->CreateUnboundValueMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FValueBundle&>(InputA).GetUnboundValueMaps().CreateIterator(),
					const_cast<FValueBundle&>(InputB).GetUnboundValueMaps().CreateIterator());

				// Append our pending entries
				FUnboundMapCollection& OutputMaps = Output.GetUnboundValueMaps();
				for (FUnboundValueMap* Map : PendingMaps)
				{
					OutputMaps.Add(Map);
				}
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			Output.Reset(InputA.GetNamedSet());
			Output.SetValueSpace(InputA.GetValueSpace());

			// Bound value maps
			{
				const FBoundMapCollection& PerValueWeightBMaps = PerValueWeightsB.GetBoundValueMaps();
				FBoundMapCollection& OutputMaps = Output.GetBoundValueMaps();

				OuterJoinBy(
					FValueTransformerListWithBoundMapCollectionJoinOp(),
					[&PerValueWeightBMaps, DefaultWeightB, FloatValueType, &OutputMaps](FRawTransformerFunc Transformer, const FBoundValueMap* MapA, const FBoundValueMap* MapB)
					{
						if (MapA == nullptr)
						{
							if (MapB == nullptr)
							{
								// No maps found for the transformer type
							}
							else
							{
								// This set map doesn't have a matching pair, duplicate it
								OutputMaps.Append(MapB->Duplicate(OutputMaps.GetAllocator()));
							}
						}
						else
						{
							if (MapB == nullptr)
							{
								// This set map doesn't have a matching pair, duplicate it
								OutputMaps.Append(MapA->Duplicate(OutputMaps.GetAllocator()));
							}
							else
							{
								if (Transformer == nullptr)
								{
									// No transformer was found for this value type, retain the one with the largest weight
									FBoundValueMap* MapCopy;
									if (DefaultWeightB >= 0.5f)
									{
										MapCopy = MapB->Duplicate(OutputMaps.GetAllocator());
									}
									else
									{
										MapCopy = MapA->Duplicate(OutputMaps.GetAllocator());
									}

									OutputMaps.Append(MapCopy);
								}
								else
								{
									// Transform our matching pair
									FBoundValueMap* OutputMap = nullptr;

									// We cannot join our weights because their value type differs
									const FAttributeMappingKey MappingKey = MapA->GetMappingKey().To(FloatValueType);
									const FBoundValueMap* PerValueWeightMapB = PerValueWeightBMaps.Find(MappingKey);

									FTransformBoundValueMapFunc TypedTransformer = reinterpret_cast<FTransformBoundValueMapFunc>(Transformer);
									(*TypedTransformer)(MapA, MapB, PerValueWeightMapB, DefaultWeightB, OutputMap, OutputMaps.GetAllocator());

									checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
									checkf(OutputMap->GetAllocator() == OutputMaps.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
									OutputMaps.Append(OutputMap);
								}
							}
						}
					},
					TransformerList->CreateBoundValueMapTransformerIterator(),
					InputA.GetBoundValueMaps().CreateConstIterator(),
					InputB.GetBoundValueMaps().CreateConstIterator());
			}

			// Name/value maps
			{
				FUnboundMapCollection& OutputMaps = Output.GetUnboundValueMaps();

				OuterJoinBy(
					FValueTransformerListWithUnboundMapCollectionJoinOp(),
					[DefaultWeightB, &OutputMaps](FRawTransformerFunc Transformer, const FUnboundValueMap* MapA, const FUnboundValueMap* MapB)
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
								OutputMaps.Append(MapB->Duplicate(OutputMaps.GetAllocator()));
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
									FUnboundValueMap* MapCopy;
									if (DefaultWeightB >= 0.5f)
									{
										MapCopy = MapB->Duplicate(OutputMaps.GetAllocator());
									}
									else
									{
										MapCopy = MapA->Duplicate(OutputMaps.GetAllocator());
									}

									OutputMaps.Append(MapCopy);
								}
								else
								{
									// Transform our matching pair in place
									FUnboundValueMap* OutputMap = nullptr;

									FTransformUnboundValueMapFunc TypedTransformer = reinterpret_cast<FTransformUnboundValueMapFunc>(Transformer);
									(*TypedTransformer)(MapA, MapB, DefaultWeightB, OutputMap, OutputMaps.GetAllocator());

									checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
									checkf(OutputMap->GetAllocator() == OutputMaps.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
									OutputMaps.Append(OutputMap);
								}
							}
						}
					},
					TransformerList->CreateUnboundValueMapTransformerIterator(),
					InputA.GetUnboundValueMaps().CreateConstIterator(),
					InputB.GetUnboundValueMaps().CreateConstIterator());
			}
		}
	}

	namespace Private
	{
		void FAccumulate_BoneTransformAttribute::TransformBoundValueMap(const FBoundValueMap* MapA, const FBoundValueMap* MapB, const FBoundValueMap* PerValueWeightMapB, float DefaultWeightB, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(MapA->GetTypedSet() == MapB->GetTypedSet());
			check(MapA->Num() == MapB->Num());

			if (OutputMap == nullptr)
			{
				const FBoundValueMap::FConstructArgs Args(MapA->GetTypedSet(), MapA->GetValueType(), OutputAllocator);
				OutputMap = MakeBoundValueMap<FBoneTransformAnimationAttribute>(Args);
			}

			check(MapA->GetTypedSet() == OutputMap->GetTypedSet());
			check(MapA->Num() == OutputMap->Num());

			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsA = CastChecked<FBoneTransformAnimationAttribute>(MapA);
			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsB = CastChecked<FBoneTransformAnimationAttribute>(MapB);
			TBoundValueMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputMap);

			const FBoneTransformAnimationAttribute* TransformPtrA = BoneTransformsA->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrB = BoneTransformsB->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* TransformPtrAEnd = TransformPtrA + BoneTransformsA->Num();

			if (const TBoundValueMap<FFloatAnimationAttribute>* PerValueWeightsB = Cast<FFloatAnimationAttribute>(PerValueWeightMapB))
			{
				check(MapA->GetTypedSet() == PerValueWeightsB->GetTypedSet());
				check(MapA->Num() == PerValueWeightsB->Num());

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

		void FAccumulate_BoneTransformAttribute::TransformUnboundValueMap(const FUnboundValueMap* MapA, const FUnboundValueMap* MapB, float WeightB, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsA = CastChecked<FBoneTransformAnimationAttribute>(MapA);
			const TUnboundValueMap<FBoneTransformAnimationAttribute>* BoneTransformsB = CastChecked<FBoneTransformAnimationAttribute>(MapB);
			TUnboundValueMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeUnboundValueMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			const ScalarRegister VWeightB(WeightB);

			OuterJoinBy(
				FUnboundValueMapJoinOp(),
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

		void FAccumulate_FloatAttribute::TransformBoundValueMap(const FBoundValueMap* MapA, const FBoundValueMap* MapB, const FBoundValueMap* PerValueWeightMapB, float DefaultWeightB, FBoundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(MapA->GetTypedSet() == MapB->GetTypedSet());
			check(MapA->Num() == MapB->Num());

			if (OutputMap == nullptr)
			{
				const FBoundValueMap::FConstructArgs Args(MapA->GetTypedSet(), MapA->GetValueType(), OutputAllocator);
				OutputMap = MakeBoundValueMap<FFloatAnimationAttribute>(Args);
			}

			check(MapA->GetTypedSet() == OutputMap->GetTypedSet());
			check(MapA->Num() == OutputMap->Num());

			const TBoundValueMap<FFloatAnimationAttribute>* FloatsA = CastChecked<FFloatAnimationAttribute>(MapA);
			const TBoundValueMap<FFloatAnimationAttribute>* FloatsB = CastChecked<FFloatAnimationAttribute>(MapB);
			TBoundValueMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputMap);

			const FFloatAnimationAttribute* FloatsPtrA = FloatsA->GetData();
			const FFloatAnimationAttribute* FloatsPtrB = FloatsB->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* FloatsPtrAEnd = FloatsPtrA + FloatsA->Num();

			if (const TBoundValueMap<FFloatAnimationAttribute>* PerValueWeightsB = Cast<FFloatAnimationAttribute>(PerValueWeightMapB))
			{
				check(MapA->GetTypedSet() == PerValueWeightsB->GetTypedSet());
				check(MapA->Num() == PerValueWeightsB->Num());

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

		void FAccumulate_FloatAttribute::TransformUnboundValueMap(const FUnboundValueMap* MapA, const FUnboundValueMap* MapB, float WeightB, FUnboundValueMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TUnboundValueMap<FFloatAnimationAttribute>* FloatsA = CastChecked<FFloatAnimationAttribute>(MapA);
			const TUnboundValueMap<FFloatAnimationAttribute>* FloatsB = CastChecked<FFloatAnimationAttribute>(MapB);
			TUnboundValueMap<FFloatAnimationAttribute>* OutputFloats = MakeUnboundValueMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FUnboundValueMapJoinOp(),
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
