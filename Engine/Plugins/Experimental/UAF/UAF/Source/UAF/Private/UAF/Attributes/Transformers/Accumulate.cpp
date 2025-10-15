// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/Transformers/Accumulate.h"

#include "UAF/Attributes/AttributeCollection.h"
#include "UAF/Attributes/AttributeSetMap.h"
#include "UAF/Attributes/IteratorUtils.h"

namespace UE::UAF::Transformers
{
	FName FAccumulate::TransformerName = TEXT("UAF::Transformers::Accumulate");

	void FAccumulate::Apply(const FAttributeValueTransformerMapPtr& TransformerMap, FAttributeCollection& CollectionA, const FAttributeCollection& CollectionB, float Alpha)
	{
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		check(CollectionA.GetNamedSet() == CollectionB.GetNamedSet());

		if (const FAttributeValueTransformerList* TransformerList = TransformerMap->Find(TransformerName))
		{
			// Keep a list of set maps that don't have a matching pair
			// These are duplicated afterwards to avoid mutating the collection while iterating
			TArray<const FAttributeSetMap*, TInlineAllocator<8>> UnmatchedSetMapsB;

			OuterJoinBy(
				FAttributeValueTransformerListWithAttributeCollectionJoinOp(),
				[Alpha, &UnmatchedSetMapsB](FRawTransformerFunc Transformer, FAttributeSetMap* SetMapA, const FAttributeSetMap* SetMapB)
				{
					if (SetMapA == nullptr)
					{
						if (SetMapB == nullptr)
						{
							// No maps found for the transformer type
						}
						else
						{
							// This set map doesn't have a matching pair
							UnmatchedSetMapsB.Add(SetMapB);
						}
					}
					else
					{
						if (SetMapB == nullptr)
						{
							// This set map doesn't have a matching pair, keep it
						}
						else
						{
							if (Transformer == nullptr)
							{
								// No transformer was found for this value type
							}
							else
							{
								// Transform our matching pair
								FTransformFunc TypedTransformer = reinterpret_cast<FTransformFunc>(Transformer);
								(*TypedTransformer)(SetMapA, SetMapB, Alpha);
							}
						}
					}
				},
				TransformerList->CreateTransformerIterator(),
				CollectionA.CreateSetMapIterator(),
				CollectionB.CreateConstSetMapIterator());

			// Duplicate any unmatched entries
			for (const FAttributeSetMap* SetMapB : UnmatchedSetMapsB)
			{
				const FAttributeMappingKey MappingKey = SetMapB->GetMappingKey();
				FAttributeSetMap* SetMapA = CollectionA.AddSetMap(MappingKey);
				checkf(SetMapA != nullptr, TEXT("Failed to add set mapping"));

				SetMapB->CopyTo(*SetMapA);
			}
		}
	}

	void FAccumulate_BoneTransformAttribute::Transform(UE::UAF::FAttributeSetMap* SetMapA, const UE::UAF::FAttributeSetMap* SetMapB, float Alpha)
	{
		check(SetMapA->GetTypedSet() == SetMapB->GetTypedSet());

		TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransformsA = static_cast<TAttributeSetMap<FBoneTransformAnimationAttribute>*>(SetMapA);
		const TAttributeSetMap<FBoneTransformAnimationAttribute>* BoneTransformsB = static_cast<const TAttributeSetMap<FBoneTransformAnimationAttribute>*>(SetMapB);

		FBoneTransformAnimationAttribute* TransformPtrA = BoneTransformsA->GetData();
		const FBoneTransformAnimationAttribute* TransformPtrB = BoneTransformsB->GetData();
		const FBoneTransformAnimationAttribute* EndTransformPtrA = TransformPtrA + BoneTransformsA->Num();

		const ScalarRegister VAlpha(Alpha);

		while (TransformPtrA < EndTransformPtrA)
		{
			TransformPtrA->Value.AccumulateWithShortestRotation(TransformPtrB->Value, VAlpha);

			TransformPtrA++;
			TransformPtrB++;
		}
	}
}
