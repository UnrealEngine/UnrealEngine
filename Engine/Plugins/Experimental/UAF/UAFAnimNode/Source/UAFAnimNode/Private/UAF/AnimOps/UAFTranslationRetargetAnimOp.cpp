// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFTranslationRetargetAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFTranslationRetargetAnimOp::FUAFTranslationRetargetAnimOp()
		: FUAFAnimOp(1, 1)
	{
		InitializeAs<FUAFTranslationRetargetAnimOp>();
	}

	FUAFTranslationRetargetAnimOp::FUAFTranslationRetargetAnimOp(const FReferencePose* const* InSourceRefPose)
		: FUAFAnimOp(1, 1)
		, SourceRefPosePtr(InSourceRefPose)
	{
		InitializeAs<FUAFTranslationRetargetAnimOp>();
	}

	void FUAFTranslationRetargetAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		SCOPED_NAMED_EVENT(AnimOp_TranslationRetarget, FColor::Green);

		const FReferencePose* SourceRefPose = SourceRefPosePtr != nullptr ? *SourceRefPosePtr : nullptr;
		if (SourceRefPose == nullptr)
		{
			// No source this frame, pass the pose through unchanged
			return;
		}

		// TODO: Retarget before remapping. The input pose on the stack is already remapped into the target
		// bone set by the time we run, but the remap can turn the root into a model-space transform, which
		// local retargeting then has to skip. Doing this now needs a LOD-pose-specific path, so defer it
		// until input poses are value bundles and the LOD pose path is gone.
		FPoseValueBundleCoWRef* InputRef = Evaluator.GetEvaluationStack().PeekMutable();
		if (InputRef->Get().IsEmpty())
		{
			return;
		}

		// Only retarget poses in the active named set. LOD pose inputs are converted into it, bundle inputs keep their own set and are skipped.
		const FAttributeNamedSetPtr& NamedSet = InputRef->Get().GetNamedSet();
		if (!NamedSet.IsValid() || NamedSet != Evaluator.GetActiveEvaluationContext().GetNamedSet())
		{
			return;
		}

		// Rebuild the cached pairs only when the source or target changes
		if (!RetargetData.IsBuiltFor(*SourceRefPose, NamedSet))
		{
			FPoseValueBundleRetargetingTools::BuildRetargetData(*SourceRefPose, NamedSet, RetargetData);
		}

		const bool bIsAdditive = InputRef->Get().IsAdditive();
		InputRef->ForceMutable();
		FPoseValueBundleRetargetingTools::RetargetTranslation(RetargetData, bIsAdditive, FPoseValueBundle::From(InputRef->GetMutable()));
	}

	TUniquePtr<FUAFAnimOp> FUAFTranslationRetargetMethodDesc::CreateOp(const FReferencePose* const* InSourceRefPose) const
	{
		return MakeUnique<FUAFTranslationRetargetAnimOp>(InSourceRefPose);
	}
} // namespace UE::UAF
