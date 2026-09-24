// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFPopAndCachePoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

namespace UE::UAF
{
	FUAFPopAndCachePoseAnimOp::FUAFPopAndCachePoseAnimOp()
	: FUAFAnimOp(1,0)
	{
		InitializeAs<FUAFPopAndCachePoseAnimOp>();
	}

	void FUAFPopAndCachePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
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

	void FUAFPopAndCachePoseAnimOp::SetCachedPoseName(const FName InPoseName)
	{
		CachedPoseName = InPoseName;
	}
}
