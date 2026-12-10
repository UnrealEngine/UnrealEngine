// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableBakeInverseMuscleActivationNode.h"

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationBake.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableBakeInverseMuscleActivationNode)

FChaosDeformableBakeInverseMuscleActivationNode::FChaosDeformableBakeInverseMuscleActivationNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosDeformableBakeInverseMuscleActivationNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);

		Chaos::FInverseMuscleActivationBakeSettings Settings;
		Settings.MaxBoneInfluences = MaxBoneInfluences;
		Chaos::FInverseMuscleActivationBakeResult Result;
		Chaos::BakeInverseMuscleActivation(InCollection, Settings, Result);
		for (const FString& Warning : Result.Warnings)
		{
			Context.Warning(FString::Printf(TEXT("BakeInverseMuscleActivation: %s"), *Warning), this, Out);
		}

		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}
