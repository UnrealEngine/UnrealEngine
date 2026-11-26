// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/WeightValueBundle.h"

namespace UE::UAF
{
	void FWeightValueBundle::InitWeights(float Weight)
	{
		const FNamedSetSchema& BundleNamedSet = GetNamedSet();

		// Reset only the bound maps, because an unbound map collection cannot hold a weight map per attribute type.
		FBoundMapCollection& BoundValueMaps = GetBoundValueMaps();
		BoundValueMaps.Reset(BundleNamedSet);
		BoundValueMaps.Reserve(BundleNamedSet.NumTypedSets());

		for (auto It = BundleNamedSet.CreateTypedSetIterator(); It; ++It)
		{
			const FTypedSetSchema& TypedSet = *It;

			TBoundValueMap<FFloatAnimationAttribute>* Weights = BoundValueMaps.Add<FFloatAnimationAttribute>(MakeWeightMappingKey(TypedSet.GetType()));
			if (ensure(Weights != nullptr))
			{
				Weights->FillWithValue(FFloatAnimationAttribute{ Weight });
			}
		}
	}
}
