// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/ChaosFleshComputeInteriorBoneWeightsNode.h"

#include "ChaosFlesh/InteriorBoneWeights.h"
#include "Internationalization/Text.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFleshComputeInteriorBoneWeightsNode)

#define LOCTEXT_NAMESPACE "ChaosFleshComputeInteriorBoneWeightsNode"

void FComputeInteriorBoneWeightsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		ChaosFlesh::FInteriorBoneWeightsParams Params;
		Params.MaxIterations = MaxIterations;
		Params.Tolerance = Tolerance;
		Params.MaxInfluences = MaxInfluences;
		Params.MinWeight = MinWeight;
		const ChaosFlesh::FInteriorBoneWeightsStats Stats = ChaosFlesh::FillInteriorBoneWeights(InCollection, Params);
		Context.Info(FText::Format(LOCTEXT("Filled", "Filled bone weights on {0} vertices."), Stats.NumFilled), this, Out);
		if (Stats.NumUnreached > 0)
		{
			Context.Warning(FText::Format(LOCTEXT("Unreached", "{0} vertices in {1} tetrahedral meshes stay without bone weights: those meshes have no weighted vertex."),
				Stats.NumUnreached, Stats.NumUnreachedComponents), this, Out);
		}
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
