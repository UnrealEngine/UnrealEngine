// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeFieldSamplerNode.h"

#include "Dataflow/StrokeField/DataflowStrokeFieldSampler.h"
#include "Dataflow/DataflowMesh.h"

FDataflowStrokeFieldSamplerNode::FDataflowStrokeFieldSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Views);
	RegisterInputConnection(&Surface);
	RegisterInputConnection(&FalloffRadius);
	RegisterInputConnection(&FacingPower);
	RegisterInputConnection(&ThicknessInfluence);
	RegisterInputConnection(&FacingFalloffDistance);
	RegisterInputConnection(&bTestOcclusion);
	RegisterInputConnection(&FallbackDirection);

	RegisterOutputConnection(&Surface, &Surface);
	RegisterOutputConnection(&Vector);
	RegisterOutputConnection(&Weight);
	RegisterOutputConnection(&Param);
}

void FDataflowStrokeFieldSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Surface))
	{
		SafeForwardInput(Context, &Surface, &Surface);
	}
	else if (Out->IsA(&Vector) || Out->IsA(&Weight) || Out->IsA(&Param))
	{
		const FDataflowStrokeViews& InViews = GetValue(Context, &Views);
		if (InViews.Views.IsEmpty())
		{
			Context.Error(TEXT("No stroke views reached this sampler, so every sample returns the fallback direction. Connect a StrokeView node's Views output."), this, Out);
		}

		UE::Dataflow::StrokeField::FEvaluatorSettings Settings;
		Settings.FalloffRadius = GetValue(Context, &FalloffRadius);
		Settings.FacingPower = GetValue(Context, &FacingPower);
		Settings.ThicknessInfluence = GetValue(Context, &ThicknessInfluence);
		Settings.FacingFalloffDistance = GetValue(Context, &FacingFalloffDistance);
		Settings.bTestOcclusion = GetValue(Context, &bTestOcclusion);
		Settings.FallbackDirection = GetValue(Context, &FallbackDirection);

		const TSharedRef<const UE::Dataflow::StrokeField::FFieldEvaluator> Evaluator =
			MakeShared<UE::Dataflow::StrokeField::FFieldEvaluator>(
				FDataflowStrokeViews(InViews), GetValue(Context, &Surface), Settings);

		if (Out->IsA(&Vector))
		{
			const TSharedRef<FDataflowStrokeFieldVectorSampler> Impl = MakeShared<FDataflowStrokeFieldVectorSampler>(Evaluator);
			SetValue(Context, FDataflowVectorSampler(Impl.ToSharedPtr()), &Vector);
		}
		else if (Out->IsA(&Weight))
		{
			const TSharedRef<FDataflowStrokeFieldFloatSampler> Impl =
				MakeShared<FDataflowStrokeFieldFloatSampler>(Evaluator, EDataflowStrokeFieldFloatOutput::Weight);
			SetValue(Context, FDataflowFloatSampler(Impl.ToSharedPtr()), &Weight);
		}
		else
		{
			const TSharedRef<FDataflowStrokeFieldFloatSampler> Impl =
				MakeShared<FDataflowStrokeFieldFloatSampler>(Evaluator, EDataflowStrokeFieldFloatOutput::Param);
			SetValue(Context, FDataflowFloatSampler(Impl.ToSharedPtr()), &Param);
		}
	}
}
