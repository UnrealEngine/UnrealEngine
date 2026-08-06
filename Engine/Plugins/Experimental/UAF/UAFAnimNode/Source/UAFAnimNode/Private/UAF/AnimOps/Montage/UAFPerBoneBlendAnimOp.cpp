// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/Montage/UAFPerBoneBlendAnimOp.h"

#include "Animation/SkeletonRemappingRegistry.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/ValueRuntime/Transformers/Interpolate.h"
#include "UAF/ValueRuntime/Transformers/Sanitize.h"
#include "UAF/ValueRuntime/ValueBundle.h"

namespace UE::UAF
{
	FUAFPerBoneBlendAnimOp::FUAFPerBoneBlendAnimOp()
		: FUAFAnimOp(2, 1)
	{
		InitializeAs<FUAFPerBoneBlendAnimOp>();
	}

	void FUAFPerBoneBlendAnimOp::SetSkeleton(const USkeleton* InSkeleton)
	{
		Skeleton = InSkeleton;
	}

	void FUAFPerBoneBlendAnimOp::SetUniformWeight(float InWeight)
	{
		UniformWeight = FMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void FUAFPerBoneBlendAnimOp::SetBoneWeights(TConstArrayView<float> InBoneWeights)
	{
		BoneWeights = InBoneWeights;
	}

	void FUAFPerBoneBlendAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "Skeleton", Skeleton.Get());
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "UniformWeight", UniformWeight);

		// Pop our inputs
		FPoseValueBundleCoWRef InputRefB = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef InputRefA = Evaluator.GetEvaluationStack().Pop();

		const FPoseValueBundle& InputA = InputRefA.Get();
		const FPoseValueBundle& InputB = InputRefB.Get();

		if (!FAnimWeight::IsRelevant(UniformWeight))
		{
			// Source has full weight, push it back even if it might be empty
			Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefA));
			return;
		}

		if (FAnimWeight::IsFullWeight(UniformWeight))
		{
			// Target pose has full weight (all per-bone weights resolve to 1), push it back
			Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefB));
			return;
		}

		if (InputA.IsEmpty())
		{
			if (InputB.IsEmpty())
			{
				// Both inputs are empty, return an empty output
				Evaluator.GetEvaluationStack().Push(MoveTemp(InputRefB));
				return;
			}

			// A is empty, initialize it with the same space as B
			InputRefA.ForceMutable();
			InputRefA.GetMutable().InitWithValueSpace(InputB.GetValueSpace());
		}
		else if (InputB.IsEmpty())
		{
			// B is empty, initialize it with the same space as A
			InputRefB.ForceMutable();
			InputRefB.GetMutable().InitWithValueSpace(InputA.GetValueSpace());
		}

		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		check(InputA.GetNamedSet() == InputB.GetNamedSet());

		FValueBundleStack PerValueWeights(Evaluator.GetActiveNamedSet());
		PerValueWeights.SetValueSpace(FValueSpace(EValueSpaceType::Local));
		BuildPerBoneValueWeights(Evaluator, Skeleton, BoneWeights, UniformWeight, PerValueWeights);

		FPoseValueBundleCoWRef& OutputRef = FindMutableCoWRef(InputRefB, InputRefA);

		if (PerValueWeights.IsEmpty())
		{
			Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, UniformWeight, OutputRef.GetMutable());
		}
		else
		{
			Transformers::FInterpolate::Apply(Evaluator.GetTransformerMap(), InputA, InputB, PerValueWeights, UniformWeight, 1.0f, OutputRef.GetMutable());
		}

		Transformers::FSanitize::Apply(Evaluator.GetTransformerMap(), OutputRef.GetMutable());

		Evaluator.GetEvaluationStack().Push(MoveTemp(OutputRef));
	}

	void BuildPerBoneValueWeights(const FUAFAnimOpValueEvaluator& Evaluator, const USkeleton* InSkeleton, TConstArrayView<float> InBoneWeights, float InUniformWeight, FValueBundleStack& OutPerValueWeights)
	{
		// Without a skeleton to map them or weights to apply there is no per-bone weighting
		if (InSkeleton == nullptr || InBoneWeights.IsEmpty())
		{
			return;
		}

		// Per-bone weights only apply to bone transforms. 
		// Curves and other attributes are absent from this map and so fall back to the uniform weight downstream.
		const FAttributeTypedSetPtr& BoneTransforms = Evaluator.GetActiveNamedSet()->FindTypedSet<FBoneTransformAnimationAttribute>();
		if (!BoneTransforms.IsValid())
		{
			return;
		}

		const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
		TBoundValueMap<FFloatAnimationAttribute>* WeightsMap = OutPerValueWeights.GetBoundValueMaps().Add<FFloatAnimationAttribute>(MappingKey);

		// Bones missing from the supplied weights fall back to the uniform weight
		WeightsMap->FillWithValue(FFloatAnimationAttribute{ InUniformWeight });
		
		const USkeleton* TargetSkeleton = Evaluator.GetActiveEvaluationContext().GetSkeleton();
		const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(InSkeleton, TargetSkeleton);

		const int32 NumBonesInSet = WeightsMap->Num();
		for (FAttributeSetIndex SetIndex(0); SetIndex < NumBonesInSet; ++SetIndex)
		{
			const FAttributeBindingIndex BindingIndex = BoneTransforms->GetBindingIndex(SetIndex);
			const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex = BindingIndex;

			int32 SourceBoneIndex = TargetSkeletonBoneIndex.GetInt();
			if (SkeletonRemapping.IsValid())
			{
				const FSkeletonPoseBoneIndex SourceSkeletonBoneIndex(SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex.GetInt()));
				SourceBoneIndex = SourceSkeletonBoneIndex.IsValid() ? SourceSkeletonBoneIndex.GetInt() : INDEX_NONE;
			}

			if (InBoneWeights.IsValidIndex(SourceBoneIndex))
			{
				WeightsMap->SetValue(SetIndex, FFloatAnimationAttribute{ InBoneWeights[SourceBoneIndex] });
			}
		}
	}
}
