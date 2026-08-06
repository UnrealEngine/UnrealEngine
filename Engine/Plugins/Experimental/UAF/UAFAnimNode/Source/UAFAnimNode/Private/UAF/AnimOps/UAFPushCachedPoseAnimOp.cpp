// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFPushCachedPoseAnimOp::FUAFPushCachedPoseAnimOp()
	: FUAFAnimOp(0,1)
	{
		InitializeAs<FUAFPushCachedPoseAnimOp>();
	}

	void FUAFPushCachedPoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "CachedPoseName", CachedPoseName);

		if (!CachedPoseName.IsNone())
		{
			if (const FPoseValueBundleCoWRef* FoundPose = Evaluator.FindCachedPose(CachedPoseName))
			{
				// Push a non-owning immutable reference to the cached pose. Because the cache entry is only written once per eval pass the reference stays valid for the rest of the pass. 
				// Downstream ops that need to mutate will pay the copy cost lazily via ForceMutable().
				// If we were to allow multi-writes per eval pass to the same cached pose name in the future, this would need to become a copy instead
				Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeImmutable(*FoundPose));
				return;
			}
		}

		// Fallback, push an empty bundle (reference pose)
		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();
		FPoseValueBundleStack EmptyBundle(AnimOpEvaluationContext.GetNamedSet());
		Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
	}

	void FUAFPushCachedPoseAnimOp::SetCachedPoseName(const FName InPoseName)
	{
		CachedPoseName = InPoseName;
	}
}
