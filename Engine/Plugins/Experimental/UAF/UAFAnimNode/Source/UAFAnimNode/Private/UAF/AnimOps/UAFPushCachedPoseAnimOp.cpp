// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"

#include "Logging/StructuredLog.h"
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
				bHasWarnedMissingCachedPose = false;
				UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "IsCachedPoseMissing", false);
				
				// Push a non-owning immutable reference to the cached pose. Because the cache entry is only written once per eval pass the reference stays valid for the rest of the pass. 
				// Downstream ops that need to mutate will pay the copy cost lazily via GetMutable().
				// If we were to allow multi-writes per eval pass to the same cached pose name in the future, this would need to become a copy instead
				Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeImmutable(*FoundPose));
				return;
			}

			// E.g. a cache only layer that was disabled and pruned no longer writes its cache
			UE_CLOGFMT(!bHasWarnedMissingCachedPose, LogAnimation, Warning,
				"FUAFPushCachedPoseAnimOp::EvaluateValues: No pose is cached under '{PoseName}' in this evaluation. Pushing a ref pose instead. [Host: {HostName}]",
				CachedPoseName, GetPathNameSafe(Evaluator.GetHostObject()));
			bHasWarnedMissingCachedPose = true;
		}

		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "IsCachedPoseMissing", true);

		// Fallback, push an empty bundle (reference pose)
		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();
		FPoseValueBundleStack EmptyBundle(AnimOpEvaluationContext.GetNamedSet());
		Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
	}

	void FUAFPushCachedPoseAnimOp::SetCachedPoseName(const FName InPoseName)
	{
		CachedPoseName = InPoseName;
		bHasWarnedMissingCachedPose = false;
	}
}
