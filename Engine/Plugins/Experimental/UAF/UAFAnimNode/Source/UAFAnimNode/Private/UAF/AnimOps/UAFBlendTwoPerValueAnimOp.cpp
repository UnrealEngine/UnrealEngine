// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFBlendTwoPerValueAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/BlendProfile/UAFBlendProfile.h"
#include "UAF/BlendMask/UAFBlendMask.h"
#include "UAF/ValueRuntime/Transformers/Interpolate.h"
#include "UAF/ValueRuntime/Transformers/Sanitize.h"
#include "UAF/ValueRuntime/ValueBundle.h"

namespace UE::UAF
{
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp()
		: FUAFAnimOp(2)
		, BlendProfile(nullptr)
		, BlendMask(nullptr)
	{
		InitializeAs<FUAFBlendTwoPerValueAnimOp>();
	}
	
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp(TNonNullPtr<UUAFBlendProfile> InBlendProfile, EAlphaBlendOption InBlendOption)
		: FUAFAnimOp(2)
		, BlendOption(InBlendOption)
		, BlendProfile(InBlendProfile)
		, BlendMask(nullptr)
	{
		InitializeAs<FUAFBlendTwoPerValueAnimOp>();
	}
	
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp(TNonNullPtr<UUAFBlendMask> InBlendMask, EAlphaBlendOption InBlendOption)
		: FUAFAnimOp(2)
    	, BlendOption(InBlendOption)
		, BlendProfile(nullptr)
    	, BlendMask(InBlendMask)
	{
		InitializeAs<FUAFBlendTwoPerValueAnimOp>();
	}

	void FUAFBlendTwoPerValueAnimOp::SetLinearWeightB(float InInterpolationAlpha)
	{
		GlobalLinearWeightB = FMath::Clamp(InInterpolationAlpha, 0.0f, 1.0f);
	}

	void FUAFBlendTwoPerValueAnimOp::SetBlendOption(EAlphaBlendOption InBlendOption)
	{
		// Blend profiles use the blend option when calculating per-value weights, blend masks do not.
		// So we should only invalidate in that case.
		bPerValueWeightsSourceChanged = BlendProfile && (InBlendOption != BlendOption);
		BlendOption = InBlendOption;
	}

	void FUAFBlendTwoPerValueAnimOp::SetBlendProfile(TObjectPtr<UUAFBlendProfile> InBlendProfile)
	{
		bPerValueWeightsSourceChanged = InBlendProfile != BlendProfile;
		BlendProfile = InBlendProfile;
		BlendMask = nullptr;
	}

	void FUAFBlendTwoPerValueAnimOp::SetBlendMask(TObjectPtr<UUAFBlendMask> InBlendMask)
	{
		bPerValueWeightsSourceChanged = InBlendMask != BlendMask;
		BlendMask = InBlendMask;
		BlendProfile = nullptr;
	}

	void FUAFBlendTwoPerValueAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

		// Pop our inputs
		FPoseValueBundleCoWRef InputRefB = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef InputRefA = Evaluator.GetEvaluationStack().Pop();

		const FPoseValueBundle& InputA = InputRefA.Get();
		const FPoseValueBundle& InputB = InputRefB.Get();

		const float GlobalEasedWeightB = FAlphaBlend::AlphaToBlendOption(GlobalLinearWeightB, BlendOption);
		const float GlobalEasedWeightA = 1.0f - GlobalEasedWeightB;

		if (!FAnimWeight::IsRelevant(GlobalEasedWeightB))
		{
			// Input A has full weight, push it back even if it might be empty
			Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefA));
		}
		else if (FAnimWeight::IsFullWeight(GlobalEasedWeightB) && !BlendMask) // Can only safely output just the Blend pose if we're not masking
		{
			// Input B has full weight, push it back even if it might be empty
			Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefB));
		}
		else
		{
			// TODO: It would be nice if we could use an immutable reference to the bind pose to avoid copying it

			if (InputA.IsEmpty())
			{
				if (InputB.IsEmpty())
				{
					// Both inputs are empty, return an empty output
					Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefB));
					return;
				}
				else
				{
					// A is empty, initialize it with the same space as B
					check(InputRefA.IsMutable());
					InputRefA.GetMutable().InitWithValueSpace(InputB.GetValueSpace());
				}
			}
			else
			{
				if (InputB.IsEmpty())
				{
					// B is empty, initialize it with the same space as A
					check(InputRefB.IsMutable());
					InputRefB.GetMutable().InitWithValueSpace(InputA.GetValueSpace());
				}
			}

			// Named sets must match as it ensures that our inputs have the same sizes/shapes
			check(InputA.GetNamedSet() == InputB.GetNamedSet());

			UpdatePerValueWeights(Evaluator);
			
			FPoseValueBundleCoWRef& OutputRef = FindMutableCoWRef(InputRefB, InputRefA);

			if (PerValueWeights.IsSet() && !PerValueWeights->IsEmpty())
			{
				if (BlendProfile)
				{
					Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, *PerValueWeights, GlobalEasedWeightB, 1.0f, OutputRef.GetMutable());
				}
				else
				{
					check(BlendMask);
					Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, *PerValueWeights, 1.0f, GlobalEasedWeightB, OutputRef.GetMutable());
				}
			}
			else
			{
				Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, GlobalEasedWeightB, OutputRef.GetMutable());
			}

			Transformers::FSanitize::Apply(Evaluator.GetTransformerMap(), OutputRef.GetMutable());

			Evaluator.GetEvaluationStack().Push(MoveTemp(OutputRef));
		}
	}

	bool FUAFBlendTwoPerValueAnimOp::ShouldUpdatePerValueWeights(FUAFAnimOpValueEvaluator& Evaluator) const
	{
		if (!PerValueWeights.IsSet() || PerValueWeights->IsEmpty() || bPerValueWeightsSourceChanged)
		{
			// First evaluation we need to init the weights
			return true;
		}
	
		if (BlendProfile)
		{
			// Blend profile per-value weights depends on linear global weight so we must always update the weights if the global weight changes.
			// For now we don't track changes to the global weight and just always refill weights for blend profiles.

			// Blend mask per-value weights do not depend upon the layer weight so they don't need reupdating.
			return true;
		}

		if (PerValueWeights->GetNamedSet() != Evaluator.GetActiveNamedSet())
		{
			// Shape of the set has changed
			return true;
		}

		return false;
	}

	void FUAFBlendTwoPerValueAnimOp::UpdatePerValueWeights(FUAFAnimOpValueEvaluator& Evaluator)
	{
		if (!ShouldUpdatePerValueWeights(Evaluator))
		{
			return;
		}
		
		if (!PerValueWeights || PerValueWeights->GetNamedSet() != Evaluator.GetActiveNamedSet())
		{
			PerValueWeights = FValueBundleHeap(Evaluator.GetActiveNamedSet());
			PerValueWeights->InitWithValueSpace(FValueSpace(EValueSpaceType::Local));
		}

		const float GlobalEasedWeightB = FAlphaBlend::AlphaToBlendOption(GlobalLinearWeightB, BlendOption);
		const float GlobalEasedWeightA = 1.0f - GlobalEasedWeightB;

		if (BlendProfile)
		{
			FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TBoundValueMap<FFloatAnimationAttribute>* BoneWeightsMap = PerValueWeights->GetBoundValueMaps().Add<FFloatAnimationAttribute>(MappingKey);

			// TODO: In the future we don't want to be using USkeleton backed blend profiles and instead should use blend profiles authored
			// for the abstract skeleton but in the meantime we can do this shim even though its a bit slow
			const UUAFBlendProfile::FSkeletonBoneWeightArray& ProfileBoneWeights = BlendProfile->GetSkeletonBoneWeights();
			BoneWeightsMap->FillWithValue(FFloatAnimationAttribute{ GlobalEasedWeightB });

			const FAttributeTypedSetPtr& BoneTransforms = Evaluator.GetActiveNamedSet()->FindTypedSet<FBoneTransformAnimationAttribute>();
			const FReferenceSkeleton& RefSkeleton = BlendProfile->GetSkeleton()->GetReferenceSkeleton();
				
			if (BlendProfile->GetType() == EUAFBlendProfileType::TimeFactor)
			{
				// For time profiles we scale the global weight by the profile value
				// and then sample the blend curve.
				for (int32 BoneIndex = 0; BoneIndex < ProfileBoneWeights.Num(); ++BoneIndex)
				{
					const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);

					FAttributeSetKey Key = BoneTransforms->FindKey(BoneName); // O(log n)
					if (Key.IsValid())
					{
						const float ProfileValue = ProfileBoneWeights[BoneIndex];
						check(ProfileValue >= 0.0f && ProfileValue <= 1.0f);
							
						const float BoneLinearWeightB = ProfileValue != 0.0f
							? FMath::Clamp(GlobalLinearWeightB / ProfileValue, 0.0f, 1.0f)
							: 1.0f;
							
						const float BoneWeightB = FAlphaBlend::AlphaToBlendOption(BoneLinearWeightB, BlendOption); // Convert linear weight to curve weight

						FAttributeSetIndex Index = BoneTransforms->FindIndex(Key); // O(log n)
						BoneWeightsMap->SetValue(Index, FFloatAnimationAttribute{ BoneWeightB });
					}
				}
			}
			else
			{
				// For weight profiles we sample the blend curve using the global weight and then
				// scale it by the profile value in both directions and normalize the result.
				for (int32 BoneIndex = 0; BoneIndex < ProfileBoneWeights.Num(); ++BoneIndex)
				{
					const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);

					FAttributeSetKey Key = BoneTransforms->FindKey(BoneName); // O(log n)
					if (Key.IsValid())
					{
						const float ProfileValue = ProfileBoneWeights[BoneIndex];
						check(ProfileValue >= 1.0f);
							
						float BoneWeightA = GlobalEasedWeightA / ProfileValue;
						float BoneWeightB = GlobalEasedWeightB * ProfileValue;

						const float SumBoneWeights = BoneWeightA + BoneWeightB;
						BoneWeightB /= SumBoneWeights;

						FAttributeSetIndex Index = BoneTransforms->FindIndex(Key); // O(log n)
						BoneWeightsMap->SetValue(Index, FFloatAnimationAttribute{ BoneWeightB });
					}
				}
			}
		}
		else if (BlendMask)
		{
			// For blend masks we fill PerValueWeights once as pre-multiplied weights.
			// The transformer multiplies these weights by the eased layer weight.
			// i.e.
			// FinalBoneInterpolationWeightB = Lerp(A, B, BoneLinearWeightB * ApplyEasing(GlobalLinearWeightB, BlendOption))
			FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TBoundValueMap<FFloatAnimationAttribute>* BoneWeightsMap = PerValueWeights->GetBoundValueMaps().Add<FFloatAnimationAttribute>(MappingKey);

			const UUAFBlendProfile::FSkeletonBoneWeightArray& MaskBoneWeights = BlendMask->GetSkeletonBoneWeights();
			BoneWeightsMap->FillWithValue(FFloatAnimationAttribute{ GlobalEasedWeightB });

			const FAttributeTypedSetPtr& BoneTransforms = Evaluator.GetActiveNamedSet()->FindTypedSet<FBoneTransformAnimationAttribute>();
			const FReferenceSkeleton& RefSkeleton = BlendMask->GetSkeleton()->GetReferenceSkeleton();
				
			for (int32 BoneIndex = 0; BoneIndex < MaskBoneWeights.Num(); ++BoneIndex)
			{
				const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);

				FAttributeSetKey Key = BoneTransforms->FindKey(BoneName); // O(log n)
				if (Key.IsValid())
				{
					const float MaskValue = MaskBoneWeights[BoneIndex];
					check(MaskValue >= 0.0f && MaskValue <= 1.0f);
						
					// We store the linear weight in the weights map and then apply the eased layer weight as a scale factor in the transformer.
					const float BoneLinearWeightB = MaskValue;

					FAttributeSetIndex Index = BoneTransforms->FindIndex(Key); // O(log n)
					BoneWeightsMap->SetValue(Index, FFloatAnimationAttribute{ BoneLinearWeightB });
				}
			}
		}
		else
		{
			PerValueWeights->Empty();
		}

		bPerValueWeightsSourceChanged = false;
	}
}