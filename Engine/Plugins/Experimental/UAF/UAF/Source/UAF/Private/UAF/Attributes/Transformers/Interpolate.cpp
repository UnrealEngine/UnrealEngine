// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/Transformers/Interpolate.h"

#include "UAF/Attributes/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FInterpolate::TransformerName = TEXT("UAF::Transformers::Interpolate");

	void FInterpolate::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& CollectionA, const FAttributeCollection& CollectionB, float Alpha, FAttributeCollection& OutputCollection)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		checkf(CollectionA.GetNamedSet() == CollectionB.GetNamedSet(), TEXT("Both input collections must use the same named set"));
		checkf(CollectionA.GetValueSpace() == CollectionB.GetValueSpace(), TEXT("Both input collections must have matching value spaces: [%s] != [%s]"), *CollectionA.GetValueSpace().ToString(), *CollectionB.GetValueSpace().ToString());

		const bool bIsOutputA = &CollectionA == &OutputCollection;
		if (bIsOutputA && !FAnimWeight::IsRelevant(Alpha))
		{
			// Our input A is our output and B is not relevant, nothing to do
			return;
		}

		const bool bIsOutputB = &CollectionB == &OutputCollection;
		if (bIsOutputB && FAnimWeight::IsFullWeight(Alpha))
		{
			// Our input B is our output and A is not relevant, nothing to do
			return;
		}

		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		if (bIsOutputA || bIsOutputB)
		{
			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = OutputCollection.GetAllocator();

			// Set maps
			{
				// Keep a list of set maps that needs to be appended to our output
				TArray<FAttributeSetMap*, TInlineAllocator<8>> PendingSetMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
					[Alpha, bIsOutputA, OutputAllocator, &PendingSetMaps](FRawTransformerFunc Transformer, FAttributeSetMap* SetMapA, FAttributeSetMap* SetMapB)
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
									FAttributeSetMap* SetMapCopy = SetMapB->Duplicate(OutputAllocator);
									PendingSetMaps.Add(SetMapCopy);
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
									FAttributeSetMap* SetMapCopy = SetMapA->Duplicate(OutputAllocator);
									PendingSetMaps.Add(SetMapCopy);
								}
							}
							else
							{
								if (Transformer == nullptr)
								{
									// No transformer was found for this value type, retain the one with the largest weight
									if (Alpha >= 0.5f)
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

									FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
									(*TypedTransformer)(SetMapA, SetMapB, Alpha, OutputSetMap, nullptr);
								}
							}
						}
					},
					TransformerList->CreateSetMapTransformerIterator(),
					// Remove the const qualifier since we'll mutate one in place as our output
					const_cast<FAttributeCollection&>(CollectionA).CreateSetMapIterator(),
					const_cast<FAttributeCollection&>(CollectionB).CreateSetMapIterator());

				// Append our pending entries
				for (FAttributeSetMap* SetMap : PendingSetMaps)
				{
					OutputCollection.AddSetMap(SetMap);
				}
			}

			// Name/value maps
			{
				// Keep a list of maps that needs to be appended to our output
				TArray<FAttributeMap*, TInlineAllocator<8>> PendingMaps;

				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
					[Alpha, bIsOutputA, OutputAllocator, &PendingMaps](FRawTransformerFunc Transformer, FAttributeMap* MapA, FAttributeMap* MapB)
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
									FAttributeMap* MapCopy = MapB->Duplicate(OutputAllocator);
									PendingMaps.Add(MapCopy);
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
									FAttributeMap* MapCopy = MapA->Duplicate(OutputAllocator);
									PendingMaps.Add(MapCopy);
								}
							}
							else
							{
								if (Transformer == nullptr)
								{
									// No transformer was found for this value type, retain the one with the largest weight
									if (Alpha >= 0.5f)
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
									(*TypedTransformer)(MapA, MapB, Alpha, OutputMap, OutputAllocator);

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
					const_cast<FAttributeCollection&>(CollectionA).CreateMapIterator(),
					const_cast<FAttributeCollection&>(CollectionB).CreateMapIterator());

				// Append our pending entries
				for (FAttributeMap* Map : PendingMaps)
				{
					OutputCollection.AddMap(Map);
				}
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			OutputCollection.Reset(CollectionA.GetNamedSet());
			OutputCollection.SetValueSpace(CollectionA.GetValueSpace());

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[Alpha, &OutputCollection](FRawTransformerFunc Transformer, const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB)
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
							FAttributeSetMap* SetMapCopy = SetMapB->Duplicate(OutputCollection.GetAllocator());
							OutputCollection.AppendSetMap(SetMapCopy);
						}
					}
					else
					{
						if (SetMapB == nullptr)
						{
							// This set map doesn't have a matching pair, duplicate it
							FAttributeSetMap* SetMapCopy = SetMapA->Duplicate(OutputCollection.GetAllocator());
							OutputCollection.AppendSetMap(SetMapCopy);
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type, retain the one with the largest weight
								FAttributeSetMap* SetMapCopy;
								if (Alpha >= 0.5f)
								{
									SetMapCopy = SetMapB->Duplicate(OutputCollection.GetAllocator());
								}
								else
								{
									SetMapCopy = SetMapA->Duplicate(OutputCollection.GetAllocator());
								}

								OutputCollection.AppendSetMap(SetMapCopy);
							}
							else
							{
								// Transform our matching pair
								FAttributeSetMap* OutputSetMap = nullptr;

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(SetMapA, SetMapB, Alpha, OutputSetMap, OutputCollection.GetAllocator());

								checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputSetMap->GetAllocator() == OutputCollection.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								OutputCollection.AppendSetMap(OutputSetMap);
							}
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				CollectionA.CreateConstSetMapIterator(),
				CollectionB.CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[Alpha, &OutputCollection](FRawTransformerFunc Transformer, const FAttributeMap* MapA, const FAttributeMap* MapB)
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
							FAttributeMap* MapCopy = MapB->Duplicate(OutputCollection.GetAllocator());
							OutputCollection.AppendMap(MapCopy);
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
								if (Alpha >= 0.5f)
								{
									MapCopy = MapB->Duplicate(OutputCollection.GetAllocator());
								}
								else
								{
									MapCopy = MapA->Duplicate(OutputCollection.GetAllocator());
								}

								OutputCollection.AppendMap(MapCopy);
							}
							else
							{
								// Transform our matching pair in place
								FAttributeMap* OutputMap = nullptr;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(MapA, MapB, Alpha, OutputMap, OutputCollection.GetAllocator());

								checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
								checkf(OutputMap->GetAllocator() == OutputCollection.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
								OutputCollection.AppendMap(OutputMap);
							}
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				CollectionA.CreateConstMapIterator(),
				CollectionB.CreateConstMapIterator());
		}
	}

	namespace Private
	{
		void FInterpolate_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB, float Alpha, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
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

			while (TransformPtrA < TransformPtrAEnd)
			{
				OutputTransformPtr->Value.Blend(TransformPtrA->Value, TransformPtrB->Value, Alpha);

				TransformPtrA++;
				TransformPtrB++;
				OutputTransformPtr++;
			}
		}

		void FInterpolate_BoneTransformAttribute::TransformMap(const FAttributeMap* MapA, const FAttributeMap* MapB, float Alpha, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransformsA = CastChecked<FBoneTransformAnimationAttribute>(MapA);
			const TAttributeMap<FBoneTransformAnimationAttribute>* BoneTransformsB = CastChecked<FBoneTransformAnimationAttribute>(MapB);
			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[&Alpha, OutputBoneTransforms](FName Name, const FBoneTransformAnimationAttribute* A, const FBoneTransformAnimationAttribute* B)
				{
					// Missing values are set to the identity
					const FTransform& ValueA = A != nullptr ? A->Value : FTransform::Identity;
					const FTransform& ValueB = B != nullptr ? B->Value : FTransform::Identity;

					FBoneTransformAnimationAttribute Output;
					Output.Value.Blend(ValueA, ValueB, Alpha);

					OutputBoneTransforms->Append(Name, Output);
				},
				BoneTransformsA->CreateConstIterator(),
				BoneTransformsB->CreateConstIterator());

			OutputMap = OutputBoneTransforms;
		}

		void FInterpolate_FloatAttribute::TransformSetMap(const FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB, float Alpha, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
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

			while (FloatsPtrA < FloatsPtrAEnd)
			{
				OutputFloatsPtr->Value = FMath::Lerp(FloatsPtrA->Value, FloatsPtrB->Value, Alpha);

				FloatsPtrA++;
				FloatsPtrB++;
				OutputFloatsPtr++;
			}
		}

		void FInterpolate_FloatAttribute::TransformMap(const FAttributeMap* MapA, const FAttributeMap* MapB, float Alpha, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			check(OutputMap == nullptr);

			const TAttributeMap<FFloatAnimationAttribute>* FloatsA = CastChecked<FFloatAnimationAttribute>(MapA);
			const TAttributeMap<FFloatAnimationAttribute>* FloatsB = CastChecked<FFloatAnimationAttribute>(MapB);
			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);

			OuterJoinBy(
				FAttributeMapJoinOp(),
				[&Alpha, OutputFloats](FName Name, const FFloatAnimationAttribute* A, const FFloatAnimationAttribute* B)
				{
					// Missing values are set to 0.0
					const float ValueA = A != nullptr ? A->Value : 0.0f;
					const float ValueB = B != nullptr ? B->Value : 0.0f;

					FFloatAnimationAttribute Output;
					Output.Value = FMath::Lerp(ValueA, ValueB, Alpha);

					OutputFloats->Append(Name, Output);
				},
				FloatsA->CreateConstIterator(),
				FloatsB->CreateConstIterator());

			OutputMap = OutputFloats;
		}
	}
}
