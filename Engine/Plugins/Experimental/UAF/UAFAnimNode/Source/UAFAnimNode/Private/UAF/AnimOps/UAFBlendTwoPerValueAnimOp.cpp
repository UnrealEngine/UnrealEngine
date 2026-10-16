// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFBlendTwoPerValueAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/BlendMask/UAFBlendMask.h"
#include "UAF/BlendProfile/UAFBlendProfile.h"
#include "UAF/BlendMask/UAFSkeletonBlendMask.h"
#include "UAF/ValueRuntime/Transformers/Interpolate.h"
#include "UAF/ValueRuntime/Transformers/Normalize.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "Logging/StructuredLog.h"

namespace UE::UAF
{
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp()
		: FUAFAnimOp(2, 1)
		, BlendProfile(nullptr)
		, BlendMask(nullptr)
	{
		InitializeAs<FUAFBlendTwoPerValueAnimOp>();
	}
	
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp(TNonNullPtr<UUAFBlendProfile> InBlendProfile, EAlphaBlendOption InBlendOption)
		: FUAFAnimOp(2, 1)
		, BlendOption(InBlendOption)
		, BlendProfile(InBlendProfile)
		, BlendMask(nullptr)
	{
		InitializeAs<FUAFBlendTwoPerValueAnimOp>();
	}
	
	FUAFBlendTwoPerValueAnimOp::FUAFBlendTwoPerValueAnimOp(TNonNullPtr<UUAFBlendMask> InBlendMask, EAlphaBlendOption InBlendOption)
		: FUAFAnimOp(2, 1)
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

	float FUAFBlendTwoPerValueAnimOp::GetLinearWeightB() const
	{
		return GlobalLinearWeightB;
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
		bPerValueWeightsSourceChanged = BlendMask != InBlendMask;
		BlendMask = InBlendMask;
		BlendProfile = nullptr;
	}

	void FUAFBlendTwoPerValueAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		SCOPED_NAMED_EVENT(AnimOp_BlendTwoPerValue, FColor::Blue);

		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "GlobalLinearWeightB", GlobalLinearWeightB);
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "BlendOption", BlendOption);
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "PerValueWeightsSourceChanged", bPerValueWeightsSourceChanged);
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "BlendProfile", BlendProfile.Get());
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "BlendMask", BlendMask.Get());

		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

		// Pop our inputs
		FPoseValueBundleCoWRef InputRefB = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef InputRefA = Evaluator.GetEvaluationStack().Pop();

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

			const bool bIsInputAEmpty = InputRefA.Get().IsEmpty();
			const bool bIsInputBEmpty = InputRefB.Get().IsEmpty();

			if (bIsInputAEmpty && bIsInputBEmpty)
			{
				// Both inputs are empty, return an empty output
				Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefB));
				return;
			}

			if (bIsInputAEmpty)
			{
				// A is empty, initialize it with the same space as B
				InputRefA.GetMutable().InitPoseWithValueSpace(InputRefB.Get().GetValueSpace());
			}
			else if (bIsInputBEmpty)
			{
				// B is empty, initialize it with the same space as A
				InputRefB.GetMutable().InitPoseWithValueSpace(InputRefA.Get().GetValueSpace());
			}
			else if (InputRefA.Get().GetValueSpace() != InputRefB.Get().GetValueSpace())
			{
				// Neither input is empty and their spaces differ, return an empty pose
				FPoseValueBundleStack EmptyBundle(AnimOpEvaluationContext.GetNamedSet());
				Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
				UE_LOGFMT(LogAnimation, Error,
					"FUAFBlendTwoPerValueAnimOp::EvaluateValues: Inputs do not share the same space. Input A [{SpaceA}] - Input B [{SpaceB}]. Returning a ref pose instead.",
					InputRefA.Get().GetValueSpace().ToString(), InputRefB.Get().GetValueSpace().ToString());
				return;
			}

			UpdatePerValueWeights(Evaluator);

			FPoseValueBundleCoWRef& OutputRef = FindMutableCoWRef(InputRefB, InputRefA);
			FPoseValueBundle& Output = OutputRef.GetMutable();

			// Getting write access to an immutable input, to initialize it or to write the output into it, performs a
			// Copy-on-Write that repoints its reference, so the inputs are only acquired once all of those have happened
			const FPoseValueBundle& InputA = InputRefA.Get();
			const FPoseValueBundle& InputB = InputRefB.Get();

			// Named sets must match as it ensures that our inputs have the same sizes/shapes
			check(&InputA.GetNamedSet() == &InputB.GetNamedSet());

			if (PerValueWeights.IsSet() && !PerValueWeights->IsEmpty())
			{
				if (BlendProfile)
				{
					Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, *PerValueWeights, GlobalEasedWeightB, 1.0f, Output);
				}
				else
				{
					check(BlendMask);
					Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, *PerValueWeights, 1.0f, GlobalEasedWeightB, Output);
				}
			}
			else
			{
				Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, GlobalEasedWeightB, Output);
			}

			Transformers::FNormalize::Apply(Evaluator.GetTransformerMap(), Output);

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

		if (&PerValueWeights->GetNamedSet() != &Evaluator.GetActiveNamedSet())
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
		
		if (!PerValueWeights || &PerValueWeights->GetNamedSet() != &Evaluator.GetActiveNamedSet())
		{
			PerValueWeights = FValueBundleHeap(Evaluator.GetActiveNamedSet());
			PerValueWeights->SetValueSpace(FValueSpace(EValueSpaceType::Local));
		}
		else if (bPerValueWeightsSourceChanged)
		{
			PerValueWeights->Reset(Evaluator.GetActiveNamedSet());
		}

		const float GlobalEasedWeightB = FAlphaBlend::AlphaToBlendOption(GlobalLinearWeightB, BlendOption);
		const float GlobalEasedWeightA = 1.0f - GlobalEasedWeightB;

		if (BlendProfile)
		{
			FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TBoundValueMap<FFloatAnimationAttribute>* BoneWeightsMap = PerValueWeights->GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(MappingKey);

			// TODO: In the future we don't want to be using USkeleton backed blend profiles and instead should use blend profiles authored
			// for the abstract skeleton but in the meantime we can do this shim even though its a bit slow
			const UUAFBlendProfile::FSkeletonBoneWeightArray& ProfileBoneWeights = BlendProfile->GetSkeletonBoneWeights();
			BoneWeightsMap->FillWithValue(FFloatAnimationAttribute{ GlobalEasedWeightB });

			const FTypedSetSchema* BoneTransforms = Evaluator.GetActiveNamedSet().FindTypedSet<FBoneTransformAnimationAttribute>();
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
			BlendMask->PopulateWeightsBundle(*PerValueWeights);
		}
		else
		{
			PerValueWeights->Empty();
		}

		bPerValueWeightsSourceChanged = false;
	}
}