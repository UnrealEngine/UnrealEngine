// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/ChaosFleshComputeMuscleActivationNode.h"

#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "ChaosFlesh/TetrahedralCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFleshComputeMuscleActivationNode)

void FComputeMuscleActivationDataNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		const TArray<int32>& InOriginIndices = GetValue(Context, &OriginIndicesIn);
		const TArray<int32>& InInsertionIndices = GetValue(Context, &InsertionIndicesIn);
		
		GeometryCollection::Facades::FMuscleActivationFacade FMuscleActivation(InCollection);
		FMuscleActivation.SetUpMuscleActivation(InOriginIndices, InInsertionIndices, ContractionVolumeScale);
		Out->SetValue(MoveTemp(InCollection), Context);
	}
}

void FComputeMuscleActivationDataNode_v2::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		TArray<int32> InOriginIndices = GetValue(Context, &OriginIndicesIn);
		TArray<int32> InInsertionIndices = GetValue(Context, &InsertionIndicesIn);

		GeometryCollection::Facades::FMuscleActivationFacade FMuscleActivation(InCollection);
		FMuscleActivation.SetUpMuscleActivation(InOriginIndices, InInsertionIndices);
		Out->SetValue(MoveTemp(InCollection), Context);
	}
}

FSetMuscleActivationParameterNode::FSetMuscleActivationParameterNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, ApplyGlobalParameters(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				// triggers node invalidation
				ParameterMethod = EParameterMethod::Global;
			}))
	, ImportAllMuscleNames(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				const FManagedArrayCollection& InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
				const GeometryCollection::Facades::FMuscleActivationFacade FMuscleActivation(InCollection);
				ParameterArray.SetNum(FMuscleActivation.NumMuscles());
				for (int32 MuscleIdx = 0; MuscleIdx < FMuscleActivation.NumMuscles(); ++MuscleIdx)
				{
					ParameterArray[MuscleIdx].MuscleName = FMuscleActivation.FindMuscleName(MuscleIdx);
					ParameterArray[MuscleIdx].ContractionVolumeScale = ContractionVolumeScale;
					ParameterArray[MuscleIdx].FiberLengthRatioAtMaxActivation = GlobalFiberLengthRatioAtMaxActivation;
					ParameterArray[MuscleIdx].MuscleLengthRatioThresholdForMaxActivation = GlobalMuscleLengthRatioThresholdForMaxActivation;
				}
			}))
	, ResetToGlobalParameters(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				for (int32 Idx = 0; Idx < ParameterArray.Num(); ++Idx)
				{
					ParameterArray[Idx].ContractionVolumeScale = ContractionVolumeScale;
					ParameterArray[Idx].FiberLengthRatioAtMaxActivation = GlobalFiberLengthRatioAtMaxActivation;
					ParameterArray[Idx].MuscleLengthRatioThresholdForMaxActivation = GlobalMuscleLengthRatioThresholdForMaxActivation;
				}
			}))
	, ApplyCustomParameters(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				// triggers node invalidation
				ParameterMethod = EParameterMethod::Custom;
			}))
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
}

void FSetMuscleActivationParameterNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		if (IsConnected(&Collection))
		{
			GeometryCollection::Facades::FMuscleActivationFacade FMuscleActivation(InCollection);
			FMuscleActivation.UpdateGlobalMuscleActivationParameters(
					ContractionVolumeScale,
					GlobalFiberLengthRatioAtMaxActivation,
					GlobalMuscleLengthRatioThresholdForMaxActivation);
			if (ParameterMethod == EParameterMethod::Custom)
			{
				// match muscle names and override parameters
				for (int32 Idx = 0; Idx < ParameterArray.Num(); ++Idx)
				{
					FPerMuscleParameter Params = ParameterArray[Idx];
					int32 MuscleIndex = FMuscleActivation.FindMuscleIndexByName(Params.MuscleName);
					if (FMuscleActivation.IsValidMuscleIndex(MuscleIndex))
					{
						FMuscleActivation.UpdateMuscleActivationParameters(
							MuscleIndex,
							Params.ContractionVolumeScale,
							Params.FiberLengthRatioAtMaxActivation,
							Params.MuscleLengthRatioThresholdForMaxActivation);
					}
				}
			}
		}
		Out->SetValue(MoveTemp(InCollection), Context);
	}
}

bool FSetMuscleActivationParameterNode::ShouldInvalidateOnPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent) const
{
	const FName ChangedPropertyName = InPropertyChangedEvent.GetMemberPropertyName();
	if (ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FSetMuscleActivationParameterNode, ParameterArray) ||
		ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FSetMuscleActivationParameterNode, ImportAllMuscleNames) ||
		ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FSetMuscleActivationParameterNode, ResetToGlobalParameters))
	{
		return false;
	}
	return true;
}