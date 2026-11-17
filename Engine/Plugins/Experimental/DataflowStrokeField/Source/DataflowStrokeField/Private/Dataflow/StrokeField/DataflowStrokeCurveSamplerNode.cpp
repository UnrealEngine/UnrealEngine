// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/StrokeField/DataflowStrokeCurveSamplerNode.h"

#include "Dataflow/DataflowMesh.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveSampler.h"

FDataflowStrokeCurveSamplerNode::FDataflowStrokeCurveSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Curves);
	RegisterInputConnection(&Surface);
	RegisterInputConnection(&FalloffRadius);
	RegisterInputConnection(&ThicknessInfluence);
	RegisterInputConnection(&NormalThreshold);
	RegisterInputConnection(&bProjectToSurfaceTangent);
	RegisterInputConnection(&FallbackDirection);

	RegisterOutputConnection(&Surface, &Surface);
	RegisterOutputConnection(&Vector);
	RegisterOutputConnection(&Weight);
	RegisterOutputConnection(&Param);
}

void FDataflowStrokeCurveSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Surface))
	{
		SafeForwardInput(Context, &Surface, &Surface);
	}
	else if (Out->IsA(&Vector) || Out->IsA(&Weight) || Out->IsA(&Param))
	{
		const FDataflowStrokeCurves& InCurves = GetValue(Context, &Curves);
		if (InCurves.Curves.IsEmpty())
		{
			Context.Error(TEXT("No stroke curves reached this sampler, so every sample returns the fallback direction. Connect a StrokeCurves node's Curves output."), this, Out);
		}

		UE::Dataflow::StrokeCurves::FCurveEvaluatorSettings Settings;
		Settings.FalloffRadius = GetValue(Context, &FalloffRadius);
		Settings.ThicknessInfluence = GetValue(Context, &ThicknessInfluence);
		Settings.NormalThreshold = GetValue(Context, &NormalThreshold);
		Settings.bProjectToSurfaceTangent = GetValue(Context, &bProjectToSurfaceTangent);
		Settings.FallbackDirection = GetValue(Context, &FallbackDirection);

		const TSharedRef<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator> Evaluator =
			MakeShared<UE::Dataflow::StrokeCurves::FCurveFieldEvaluator>(
				FDataflowStrokeCurves(InCurves), GetValue(Context, &Surface), Settings);

		// All three outputs are set from the one evaluator, because each is evaluated separately and
		// would otherwise build its own: three copies of the surface mesh, three AABB trees and
		// three curve caches for one drawing. Setting them together leaves the other two cached.
		const TSharedRef<FDataflowStrokeCurveVectorSampler> VectorImpl =
			MakeShared<FDataflowStrokeCurveVectorSampler>(Evaluator);
		SetValue(Context, FDataflowVectorSampler(VectorImpl.ToSharedPtr()), &Vector);

		const TSharedRef<FDataflowStrokeCurveFloatSampler> WeightImpl =
			MakeShared<FDataflowStrokeCurveFloatSampler>(Evaluator, EDataflowStrokeCurveFloatOutput::Weight);
		SetValue(Context, FDataflowFloatSampler(WeightImpl.ToSharedPtr()), &Weight);

		const TSharedRef<FDataflowStrokeCurveFloatSampler> ParamImpl =
			MakeShared<FDataflowStrokeCurveFloatSampler>(Evaluator, EDataflowStrokeCurveFloatOutput::Param);
		SetValue(Context, FDataflowFloatSampler(ParamImpl.ToSharedPtr()), &Param);
	}
}
