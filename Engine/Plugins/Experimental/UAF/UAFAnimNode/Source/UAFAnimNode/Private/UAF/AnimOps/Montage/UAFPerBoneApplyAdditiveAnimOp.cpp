// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/Montage/UAFPerBoneApplyAdditiveAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/Montage/UAFPerBoneBlendAnimOp.h"
#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"
#include "UAF/ValueRuntime/Transformers/BoneSpace.h"
#include "UAF/ValueRuntime/Transformers/Sanitize.h"
#include "UAF/ValueRuntime/ValueBundle.h"

namespace UE::UAF
{
	FUAFPerBoneApplyAdditiveAnimOp::FUAFPerBoneApplyAdditiveAnimOp()
		: FUAFAnimOp(2, 1)
	{
		InitializeAs<FUAFPerBoneApplyAdditiveAnimOp>();
	}

	void FUAFPerBoneApplyAdditiveAnimOp::SetSkeleton(const USkeleton* InSkeleton)
	{
		Skeleton = InSkeleton;
	}

	void FUAFPerBoneApplyAdditiveAnimOp::SetUniformWeight(float InWeight)
	{
		UniformWeight = FMath::Clamp(InWeight, 0.0f, 1.0f);
	}

	void FUAFPerBoneApplyAdditiveAnimOp::SetBoneWeights(TConstArrayView<float> InBoneWeights)
	{
		BoneWeights = InBoneWeights;
	}

	void FUAFPerBoneApplyAdditiveAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "Skeleton", Skeleton.Get());
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "UniformWeight", UniformWeight);

		// Pop our inputs - the additive being on top and base the next underneath
		FPoseValueBundleCoWRef AdditiveInput = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef BaseInput = Evaluator.GetEvaluationStack().Pop();

		// The base is written in-place when the additive is applied, so ensure we have an owning mutable copy.
		BaseInput.ForceMutable();

		const FPoseValueBundle& Additive = AdditiveInput.Get();
		FPoseValueBundle& Base = BaseInput.GetMutable();

		// If the additive is not relevant or empty, we simply fall back to the base pose
		if (!FAnimWeight::IsRelevant(UniformWeight) || Additive.IsEmpty())
		{
			Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
			return;
		}

		// If the additive animation is not empty, but it also is not an additive warn the user and fall back to the base pose
		if (!Additive.IsAdditive())
		{
			Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
			UE_LOGF(LogAnimation, Error, "FUAFPerBoneApplyAdditiveAnimOp::EvaluateValues - The provided additive animation is not an additive");
			return;
		}

		// If the base is empty init it with default values
		if (Base.IsEmpty())
		{
			check(BaseInput.IsMutable());
			BaseInput.GetMutable().InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			UE_LOGF(LogAnimation, Warning, "FUAFPerBoneApplyAdditiveAnimOp::EvaluateValues - The base input is empty. Will use a ref pose instead.");
		}

		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		check(&Base.GetNamedSet() == &Additive.GetNamedSet());

		// If our additive input is in mesh rotation space, we ensure our base is in that space as well
		bool bHasToConvertBaseToMeshSpace = false;
		if (Additive.GetValueSpace().GetMixedSpaceFlags() == EMixedSpaceFlags::MeshRotation)
		{
			const FValueSpace BaseSpace = Base.GetValueSpace();
			bHasToConvertBaseToMeshSpace = BaseSpace.GetMixedSpaceFlags() != EMixedSpaceFlags::MeshRotation;
		}

		if (bHasToConvertBaseToMeshSpace)
		{
			Transformers::FBoneSpace::LocalToMeshRotation(Base, Base);
		}

		if (Skeleton != nullptr && !BoneWeights.IsEmpty())
		{
			FValueBundleStack PerValueWeights(Evaluator.GetActiveNamedSet());
			BuildPerBoneValueWeights(Evaluator, Skeleton, BoneWeights, UniformWeight, PerValueWeights);
			Transformers::FApplyAdditiveSpace::Apply(Evaluator.GetTransformerMap(), Base, Additive, PerValueWeights, UniformWeight, Base);
		}
		else
		{
			Transformers::FApplyAdditiveSpace::Apply(Evaluator.GetTransformerMap(), Base, Additive, UniformWeight, Base);
		}

		if (bHasToConvertBaseToMeshSpace)
		{
			Transformers::FBoneSpace::MeshRotationToLocal(Base, Base);
		}

		Transformers::FSanitize::Apply(Evaluator.GetTransformerMap(), Base);
		Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
	}
}
