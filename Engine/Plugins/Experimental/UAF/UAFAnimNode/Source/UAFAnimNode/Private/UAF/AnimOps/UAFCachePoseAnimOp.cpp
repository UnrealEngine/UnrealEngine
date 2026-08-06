// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFCachePoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFCachePoseAnimOp::FUAFCachePoseAnimOp()
	: FUAFAnimOp(1,0)
	{
		InitializeAs<FUAFCachePoseAnimOp>();
	}

	void FUAFCachePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "CachedPoseName", CachedPoseName);

		// Always pop to keep the stack accounting consistent with the (1,0) input/output.
		// If no cache name is set the source is discarded, otherwise ownership moves into the cache map.
		FPoseValueBundleCoWRef Input = Evaluator.GetEvaluationStack().Pop();
		if (!CachedPoseName.IsNone())
		{
			Evaluator.CachePose(CachedPoseName, MoveTemp(Input));
		}
		else
		{
			UE_LOGF(LogAnimation, Error, "Tried to cache a pose with an invalid Name, the pose will be popped but not cached.");
		}
	}

	void FUAFCachePoseAnimOp::SetCachedPoseName(const FName InPoseName)
	{
		CachedPoseName = InPoseName;
	}
}
