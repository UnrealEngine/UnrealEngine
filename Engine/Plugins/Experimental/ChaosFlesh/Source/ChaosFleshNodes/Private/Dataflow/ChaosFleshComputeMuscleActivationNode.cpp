// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/ChaosFleshComputeMuscleActivationNode.h"

#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "ChaosFlesh/TetrahedralCollection.h"
#include "Engine/SkeletalMesh.h"
#include "Dataflow/DataflowSelection.h"
#include "ChaosFlesh/ChaosFlesh.h"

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
		if (!FMuscleActivation.SetUpMuscleActivation(InOriginIndices, InInsertionIndices))
		{
			Context.Warning(TEXT("Setup failed, please check the Log for more info."), this, Out);
		}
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
					ParameterArray[MuscleIdx].InflationVolumeScale = GlobalInflationVolumeScale;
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
					ParameterArray[Idx].InflationVolumeScale = GlobalInflationVolumeScale;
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
					GlobalMuscleLengthRatioThresholdForMaxActivation,
					GlobalInflationVolumeScale);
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
							Params.MuscleLengthRatioThresholdForMaxActivation,
							Params.InflationVolumeScale);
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

FReadSkeletalMeshCurvesDataflowNode::FReadSkeletalMeshCurvesDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, ImportSKMCurveNames(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				CurveMuscleNameArray.Empty();
				if (TObjectPtr<const USkeletalMesh> InSkeletalMesh = GetValue(Context, &SkeletalMesh))
				{
					for (const UAssetUserData* AssetUserData : *InSkeletalMesh->GetAssetUserDataArray())
					{
						if (const UAnimCurveMetaData* AnimCurveMetaData = Cast<UAnimCurveMetaData>(AssetUserData))
						{
							TArray<FName> CurveNamesArray;
							AnimCurveMetaData->GetCurveMetaDataNames(CurveNamesArray);
							CurveNamesArray.Sort([](const FName& A, const FName& B)
							{
								return A.ToString() < B.ToString();
							});

							for (FName Curvename : CurveNamesArray)
							{
								CurveMuscleNameArray.Add(FCurveMuscleName(Curvename.ToString(), FString()));
							}
						}
					}
				}
			}))
	, AssignSKMCurveToMuscle(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				// just triggers node invalidation
			}))
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SkeletalMesh);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&GeometrySelection);
}

void FReadSkeletalMeshCurvesDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection) || Out->IsA(&GeometrySelection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		GeometryCollection::Facades::FMuscleActivationFacade MuscleActivationFacade(InCollection);
		TArray<int32> MuscleCurveGeometry;
		if (MuscleActivationFacade.IsValid())
		{
			for (const FCurveMuscleName& CurveMuscleName : CurveMuscleNameArray)
			{
				const int32 MuscleIdx = MuscleActivationFacade.AssignCurveName(CurveMuscleName.CurveName, CurveMuscleName.MuscleName);
				if (MuscleIdx != INDEX_NONE)
				{
					MuscleCurveGeometry.Add(MuscleActivationFacade.FindMuscleGeometryIndex(MuscleIdx));
				}
				else
				{
					UE_LOG(LogChaosFlesh, Error,
						TEXT("ReadSkeletalMeshCurves: Geometry %s (connecting to curve %s) is not an active muscle."),
						*CurveMuscleName.MuscleName, *CurveMuscleName.CurveName);
				}
			}
		}
		FDataflowGeometrySelection OutGeometrySelection;
		OutGeometrySelection.Initialize(InCollection.NumElements(FGeometryCollection::GeometryGroup), false);
		OutGeometrySelection.SetFromArray(MuscleCurveGeometry);
		SetValue(Context, MoveTemp(InCollection), &Collection);
		SetValue(Context, MoveTemp(OutGeometrySelection), &GeometrySelection);
	}
}

bool FReadSkeletalMeshCurvesDataflowNode::ShouldInvalidateOnPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent) const
{
	const FName ChangedPropertyName = InPropertyChangedEvent.GetMemberPropertyName();
	return !(ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FReadSkeletalMeshCurvesDataflowNode, CurveMuscleNameArray) ||
		ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FReadSkeletalMeshCurvesDataflowNode, ImportSKMCurveNames));
}