// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/BlendMask/PerValueWeightUtils.h"

#include "Animation/AnimRootMotionProvider.h"
#include "UAF/Attributes/AttributeBindingIndex.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/BoundValueMap.h"
#include "UAF/ValueRuntime/WeightValueBundle.h"

namespace UE::UAF
{
	void SetRootMotionWeightFromRootBone(FWeightValueBundle& PerValueWeights)
	{
		const FNamedSetSchema& NamedSet = PerValueWeights.GetNamedSet();
		const FTypedSetSchema* Bones = NamedSet.FindTypedSet<FBoneTransformAnimationAttribute>();
		const FTypedSetSchema* Transforms = NamedSet.FindTypedSet<FTransformAnimationAttribute>();
		if (Bones && Transforms)
		{
			const FAttributeSetIndex RootBoneIndex = Bones->GetIndex(FAttributeBindingIndex(FSkeletonPoseBoneIndex(0)));
			const FAttributeSetIndex RootMotionIndex = Transforms->FindIndex(UE::Anim::IAnimRootMotionProvider::AttributeName);
			if (RootBoneIndex.IsValid() && RootMotionIndex.IsValid())
			{
				const TBoundValueMap<FFloatAnimationAttribute>* BoneWeightsMap = PerValueWeights.FindWeights<FBoneTransformAnimationAttribute>();
				TBoundValueMap<FFloatAnimationAttribute>* TransformWeightsMap = PerValueWeights.FindWeights<FTransformAnimationAttribute>();
				TransformWeightsMap->SetValue(RootMotionIndex, BoneWeightsMap->GetValue(RootBoneIndex));
			}
		}
	}

	void PopulateCurveAndAttributeWeights(
		FWeightValueBundle& PerValueWeights,
		const UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement>& CurveWeights,
		TConstArrayView<FBlendProfileStandaloneCachedData::FMaskedAttributeWeight> AttributeWeights,
		float DefaultWeight,
		TFunctionRef<float(float)> MapEntryWeight)
	{
		for (FNamedSetSchema::FTypedSetIterator TypedSetIt = PerValueWeights.GetNamedSet().CreateTypedSetIterator(); TypedSetIt; ++TypedSetIt)
		{
			const FTypedSetSchema& TypedSet = *TypedSetIt;
			const UScriptStruct* AttributeType = TypedSet.GetType();
			if (AttributeType == FBoneTransformAnimationAttribute::StaticStruct() || TypedSet.IsEmpty())
			{
				continue;
			}

			TBoundValueMap<FFloatAnimationAttribute>* AttributeWeightsMap = PerValueWeights.FillWeights(AttributeType, DefaultWeight);

			if (AttributeType == FTransformAnimationAttribute::StaticStruct())
			{
				SetRootMotionWeightFromRootBone(PerValueWeights);
			}
			else if (AttributeType == FFloatAnimationAttribute::StaticStruct())
			{
				CurveWeights.ForEachElement([&TypedSet, AttributeWeightsMap, &MapEntryWeight](const UE::Anim::FCurveElement& Curve)
					{
						const FAttributeSetIndex Index = TypedSet.FindIndex(Curve.Name);
						if (Index.IsValid())
						{
							AttributeWeightsMap->SetValue(Index, FFloatAnimationAttribute{ MapEntryWeight(Curve.Value) });
						}
					});
			}

			for (const FBlendProfileStandaloneCachedData::FMaskedAttributeWeight& AttributeWeight : AttributeWeights)
			{
				const FAttributeSetIndex Index = TypedSet.FindIndex(AttributeWeight.Attribute.GetName());
				if (Index.IsValid())
				{
					AttributeWeightsMap->SetValue(Index, FFloatAnimationAttribute{ MapEntryWeight(AttributeWeight.Weight) });
				}
			}
		}
	}
}
