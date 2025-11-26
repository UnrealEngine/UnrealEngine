// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/Transformers/Overwrite.h"

#include "UAF/Attributes/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FOverwrite::TransformerName = TEXT("UAF::Transformers::Overwrite");

	void FOverwrite::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, const FAttributeCollection& SourceCollection, float Alpha, FAttributeCollection& OutputCollection)
	{
		const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName);
		if (TransformerList == nullptr)
		{
			// No transformer implementations have been registered
			return;
		}

		if (&SourceCollection == &OutputCollection)
		{
			if (FAnimWeight::IsFullWeight(Alpha))
			{
				// Our input is our output and it has full weight, nothing to do
				return;
			}

			// Our output collection matches one of our inputs, we'll modify it in place
			FReallocFun OutputAllocator = OutputCollection.GetAllocator();

			// Set maps
			{
				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
					[Alpha, OutputAllocator](FRawTransformerFunc Transformer, FAttributeSetMap* SourceSetMap)
					{
						if (SourceSetMap == nullptr)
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
								FAttributeSetMap* OutputSetMap = SourceSetMap;

								FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
								(*TypedTransformer)(SourceSetMap, Alpha, OutputSetMap, nullptr);
							}
						}
					},
					TransformerList->CreateSetMapTransformerIterator(),
					// Our input is our output
					OutputCollection.CreateSetMapIterator());
			}

			// Name/value maps
			{
				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
					[Alpha, OutputAllocator](FRawTransformerFunc Transformer, FAttributeMap* SourceMap)
					{
						if (SourceMap == nullptr)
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
								FAttributeMap* OutputMap = SourceMap;

								FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
								(*TypedTransformer)(SourceMap, Alpha, OutputMap, nullptr);
							}
						}
					},
					TransformerList->CreateMapTransformerIterator(),
					// Our input is our output
					OutputCollection.CreateMapIterator());
			}
		}
		else
		{
			// Our output collection isn't either of our inputs, reset it
			OutputCollection.Reset(SourceCollection.GetNamedSet());
			OutputCollection.SetValueSpace(SourceCollection.GetValueSpace());

			// Set maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp(),
				[Alpha, &OutputCollection](FRawTransformerFunc Transformer, const FAttributeSetMap* SetMapA)
				{
					if (SetMapA == nullptr)
					{
						// No maps found for the transformer type
					}
					else
					{
						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain it as-is
							FAttributeSetMap* SetMapCopy = SetMapA->Duplicate(OutputCollection.GetAllocator());
							OutputCollection.AppendSetMap(SetMapCopy);
						}
						else
						{
							// Transform our matching pair
							FAttributeSetMap* OutputSetMap = nullptr;

							FTransformSetMapFunc TypedTransformer = reinterpret_cast<FTransformSetMapFunc>(Transformer);
							(*TypedTransformer)(SetMapA, Alpha, OutputSetMap, OutputCollection.GetAllocator());

							checkf(OutputSetMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
							checkf(OutputSetMap->GetAllocator() == OutputCollection.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
							OutputCollection.AppendSetMap(OutputSetMap);
						}
					}
				},
				TransformerList->CreateSetMapTransformerIterator(),
				SourceCollection.CreateConstSetMapIterator());

			// Name/value maps
			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionMapJoinOp(),
				[Alpha, &OutputCollection](FRawTransformerFunc Transformer, const FAttributeMap* MapA)
				{
					if (MapA == nullptr)
					{
						// No maps found for the transformer type
					}
					else
					{
						if (Transformer == nullptr)
						{
							// No transformer was found for this value type, retain it as-is
							FAttributeMap* MapCopy = MapA->Duplicate(OutputCollection.GetAllocator());
							OutputCollection.AppendMap(MapCopy);
						}
						else
						{
							// Transform our matching pair
							FAttributeMap* OutputMap = nullptr;

							FTransformMapFunc TypedTransformer = reinterpret_cast<FTransformMapFunc>(Transformer);
							(*TypedTransformer)(MapA, Alpha, OutputMap, OutputCollection.GetAllocator());

							checkf(OutputMap != nullptr, TEXT("Transformer function is responsible for allocating an output buffer"));
							checkf(OutputMap->GetAllocator() == OutputCollection.GetAllocator(), TEXT("Transformer function is responsible for allocating using the output allocator"));
							OutputCollection.AppendMap(OutputMap);
						}
					}
				},
				TransformerList->CreateMapTransformerIterator(),
				SourceCollection.CreateConstMapIterator());
		}
	}

	namespace Private
	{
		void FOverwrite_BoneTransformAttribute::TransformSetMap(const FAttributeSetMap* SetMap, float Alpha, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(SetMap->GetTypedSet(), SetMap->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FBoneTransformAnimationAttribute>(Args);
			}

			check(SetMap->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(SetMap->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(SetMap);
			TAttributeSetMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputSetMap);

			const FBoneTransformAnimationAttribute* InputTransformPtr = InputBoneTransforms->GetData();
			FBoneTransformAnimationAttribute* OutputTransformPtr = OutputBoneTransforms->GetData();
			const FBoneTransformAnimationAttribute* InputTransformPtrEnd = InputTransformPtr + InputBoneTransforms->Num();

			const ScalarRegister VAlpha(Alpha);

			while (InputTransformPtr < InputTransformPtrEnd)
			{
				OutputTransformPtr->Value = InputTransformPtr->Value * VAlpha;

				InputTransformPtr++;
				OutputTransformPtr++;
			}
		}

		void FOverwrite_BoneTransformAttribute::TransformMap(const FAttributeMap* Map, float Alpha, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			const bool bAllocateOutput = OutputMap == nullptr;
			if (bAllocateOutput)
			{
				OutputMap = MakeAttributeMap<FBoneTransformAnimationAttribute>(OutputAllocator);
			}

			const TAttributeMap<FBoneTransformAnimationAttribute>* InputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(Map);
			TAttributeMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = CastChecked<FBoneTransformAnimationAttribute>(OutputMap);

			const ScalarRegister VAlpha(Alpha);

			if (bAllocateOutput)
			{
				// We allocated a new output, append to it
				for (auto It = InputBoneTransforms->CreateConstIterator(); It; ++It)
				{
					FBoneTransformAnimationAttribute Output{ It.GetValue()->Value * VAlpha };
					OutputBoneTransforms->Append(It.GetName(), Output);
				}
			}
			else
			{
				// We overwrite in place
				check(InputBoneTransforms == OutputBoneTransforms);
				for (auto It = OutputBoneTransforms->CreateIterator(); It; ++It)
				{
					It.GetValue()->Value *= VAlpha;
				}
			}
		}

		void FOverwrite_FloatAttribute::TransformSetMap(const FAttributeSetMap* SetMap, float Alpha, FAttributeSetMap*& OutputSetMap, FReallocFun OutputAllocator)
		{
			if (OutputSetMap == nullptr)
			{
				const FAttributeSetMap::FConstructArgs Args(SetMap->GetTypedSet(), SetMap->GetValueType(), OutputAllocator);
				OutputSetMap = MakeAttributeSetMap<FFloatAnimationAttribute>(Args);
			}

			check(SetMap->GetTypedSet() == OutputSetMap->GetTypedSet());
			check(SetMap->Num() == OutputSetMap->Num());

			const TAttributeSetMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(SetMap);
			TAttributeSetMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputSetMap);

			const FFloatAnimationAttribute* FloatsPtr = InputFloats->GetData();
			FFloatAnimationAttribute* OutputFloatsPtr = OutputFloats->GetData();
			const FFloatAnimationAttribute* FloatsPtrEnd = FloatsPtr + InputFloats->Num();

			while (FloatsPtr < FloatsPtrEnd)
			{
				OutputFloatsPtr->Value = FloatsPtr->Value * Alpha;

				FloatsPtr++;
				OutputFloatsPtr++;
			}
		}

		void FOverwrite_FloatAttribute::TransformMap(const FAttributeMap* Map, float Alpha, FAttributeMap*& OutputMap, FReallocFun OutputAllocator)
		{
			const bool bAllocateOutput = OutputMap == nullptr;
			if (bAllocateOutput)
			{
				OutputMap = MakeAttributeMap<FFloatAnimationAttribute>(OutputAllocator);
			}

			const TAttributeMap<FFloatAnimationAttribute>* InputFloats = CastChecked<FFloatAnimationAttribute>(Map);
			TAttributeMap<FFloatAnimationAttribute>* OutputFloats = CastChecked<FFloatAnimationAttribute>(OutputMap);

			if (bAllocateOutput)
			{
				// We allocated a new output, append to it
				for (auto It = InputFloats->CreateConstIterator(); It; ++It)
				{
					FFloatAnimationAttribute Output{ It.GetValue()->Value * Alpha };
					OutputFloats->Append(It.GetName(), Output);
				}
			}
			else
			{
				// We overwrite in place
				check(InputFloats == OutputFloats);
				for (auto It = OutputFloats->CreateIterator(); It; ++It)
				{
					It.GetValue()->Value *= Alpha;
				}
			}
		}
	}
}
