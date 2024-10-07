// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode_RigMapper.h"

#include "UObject/SoftObjectPath.h"
#include "RigMapperDefinition.h"
#include "Animation/AnimCurveUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstanceProxy.h"
#include "RigMapperLog.h"

DEFINE_STAT(STAT_RigMapperEvaluateNode);
DEFINE_STAT(STAT_RigMapperEvaluateRig);
DEFINE_STAT(STAT_RigMapperEvaluateAllRigs);
DEFINE_STAT(STAT_RigMapperInitialize);
DEFINE_STAT(STAT_RigMapperSetCurves);

FAnimNode_RigMapper::FAnimNode_RigMapper()
{
}

FAnimNode_RigMapper::~FAnimNode_RigMapper()
{
	
}

void FAnimNode_RigMapper::OnInitializeAnimInstance(const FAnimInstanceProxy* InProxy,
                                                   const UAnimInstance* InAnimInstance)
{
	FAnimNode_Base::OnInitializeAnimInstance(InProxy, InAnimInstance);
}

void FAnimNode_RigMapper::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread)
	FAnimNode_Base::Initialize_AnyThread(Context);

	//GetEvaluateGraphExposedInputs().Execute(Context);
	
	SourcePose.Initialize(Context);
}

void FAnimNode_RigMapper::GatherDebugData(FNodeDebugData& DebugData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(GatherDebugData)
	FString DebugLine = DebugData.GetNodeName(this);
	
	DebugLine += FString::Printf(TEXT("(Alpha: %f, Definitions: "), Alpha);
	for (int32 DefinitionIndex = 0; DefinitionIndex < Definitions.Num(); DefinitionIndex++)
	{
		DebugLine += FString::Printf(TEXT("%d: %s"), DefinitionIndex, Definitions[DefinitionIndex] ? *Definitions[DefinitionIndex]->GetName() : TEXT("NULL"));
	}
	DebugLine += ")";
	
	DebugData.AddDebugItem(DebugLine);
}

void FAnimNode_RigMapper::PreUpdate(const UAnimInstance* InAnimInstance)
{
	FAnimNode_Base::PreUpdate(InAnimInstance);
	
	// Need reinit if the definitions in use have changed.
	// todo: check against definition property changes? 
	bool bReInit = false;

	// If definitions were loaded from the SKM asset user data, they take priority and are the ones we will check against
	TArray<TObjectPtr<URigMapperDefinition>>* DefinitionsToCheck = &Definitions;
	if (LoadedUserData)
	{
		DefinitionsToCheck = &LoadedUserData->Definitions;
	}

	check(DefinitionsToCheck);

	// Otherwise, reinit if the definitions are not the same
	if (DefinitionsToCheck->Num() != LoadedDefinitions.Num())
	{
		bReInit = true;
	}
	else
	{
		for (int32 DefinitionIndex = 0; DefinitionIndex < DefinitionsToCheck->Num(); DefinitionIndex++)
		{
			if ((*DefinitionsToCheck)[DefinitionIndex] != LoadedDefinitions[DefinitionIndex] || !(*DefinitionsToCheck)[DefinitionIndex]->IsDefinitionValidated()) // check if individual definition has been changed or editted
			{
				bReInit = true;
				break;
			}
		}	
	}
	if (bReInit)
	{
		USkeletalMesh* TargetMesh = InAnimInstance && InAnimInstance->GetSkelMeshComponent() ? InAnimInstance->GetSkelMeshComponent()->GetSkeletalMeshAsset() : nullptr;
		InitializeRigMapping(TargetMesh);		
	}
	// todo: Allow override of user data (from BP etc...)
}

void FAnimNode_RigMapper::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread)

	GetEvaluateGraphExposedInputs().Execute(Context);
	SourcePose.Update(Context);

	// todo: update cache if needed (config or skeleton curves changed)
}

void FAnimNode_RigMapper::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)

	FAnimNode_Base::CacheBones_AnyThread(Context);

	SourcePose.CacheBones(Context);

	FBoneContainer& RequiredBones = Context.AnimInstanceProxy->GetRequiredBones();
	if (RequiredBones.IsValid())
	{
		// todo: cache bones if required
		// const FCompactPoseBoneIndex CompactPoseBoneIndex = RequiredBones.MakeCompactPoseIndex();
	}
		
	USkeletalMesh* TargetMesh = Context.AnimInstanceProxy->GetSkelMeshComponent() ? Context.AnimInstanceProxy->GetSkelMeshComponent()->GetSkeletalMeshAsset() : nullptr;
	InitializeRigMapping(TargetMesh);		
}

void FAnimNode_RigMapper::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread)
	
	if (IsLODEnabled(Output.AnimInstanceProxy))
	{
		SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateNode);
		
		SourcePose.Evaluate(Output);

		if (Alpha > 0.f)
		{
			EvaluateRigMapping(Output);
		}
	}
}

// todo: handle bones
void FAnimNode_RigMapper::EvaluateRigMapping(FPoseContext& Output) const
{
	SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateAllRigs);

	// We need tp cache current curve values for possible Lerp using given alpha
	TArray<double> InputValues;
	
	for (int32 RigMapperIndex = 0; RigMapperIndex < RigMappers.Num(); RigMapperIndex++)
	{
		const TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = RigMappers[RigMapperIndex];
		RigMapper->SetDirty();
		
		// Set first rig mapper's input values from current pose
		if (RigMapperIndex == 0)
		{
			// Retrieve values from current pose
			InputValues.AddZeroed(InputCurveMappings.Num());
			UE::Anim::FCurveUtils::BulkGet(Output.Curve, InputCurveMappings, 
	[&InputValues](const FRigMapperCurveMapping& InBulkElement, const float InValue)
				{
					InputValues[InBulkElement.CurveIndex] = InValue;
				}
			);

			// Set first rig mapper's input values from current pose
			for (int32 InputIndex = 0; InputIndex < InputValues.Num(); InputIndex++)
			{
				RigMapper->SetDirectValue(InputIndex, InputValues[InputIndex]);
			}
		}
		else
		{
			// Other RigMappers: Link/Map prev rig mapper outputs to current inputs
			check(IndexMaps.IsValidIndex(RigMapperIndex - 1))
			const FRigMapperIndexMap& IndexMapping = IndexMaps[RigMapperIndex - 1];

			// Get output values from previous rig mapper
			TArray<double> PrevOutputValuesInOrder;
			{
				SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateRig);
				PrevOutputValuesInOrder = RigMappers[RigMapperIndex - 1]->GetOutputValuesInOrder();
			}

			// Set input values for current rig mapper
			for (int32 InputIndex = 0; InputIndex < IndexMapping.Num(); InputIndex++)
			{
				if (const int32 OutputIndex = IndexMapping[InputIndex]; OutputIndex != INDEX_NONE)
				{
					RigMapper->SetDirectValue(InputIndex, PrevOutputValuesInOrder[OutputIndex]);
				}
			}
		}
	}
	
	// Set current pose from last rig mapper's output values 
	if (!RigMappers.IsEmpty())
	{
		// Retrieve last rig mapper output values
		TArray<double> OutputValues;
		{
			SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateRig);
			OutputValues = RigMappers.Last()->GetOutputValuesInOrder();
		}

		{
			SCOPE_CYCLE_COUNTER(STAT_RigMapperSetCurves);

			// Set all output curves for current pose from the given output values. Possibly lerping with current values depending on Alpha.
			UE::Anim::FCurveUtils::BulkSet(Output.Curve, OutputCurveMappings, 
						[&InputValues, &OutputValues, LerpAlpha=Alpha](const FRigMapperOutputCurveMapping& InBulkElement)
				{
					float Value = OutputValues[InBulkElement.CurveIndex];
							
					if (InputValues.IsValidIndex(InBulkElement.InputCurveIndex))
					{
						Value = FMath::Lerp(InputValues[InBulkElement.InputCurveIndex], Value, LerpAlpha);
					}
					return Value;
				}
			);
		}
	}
}

int32 FAnimNode_RigMapper::GetLODThreshold() const
{
	return LODThreshold;
}

bool FAnimNode_RigMapper::InitializeRigMapping(USkeletalMesh* TargetMesh)
{
	SCOPE_CYCLE_COUNTER(STAT_RigMapperInitialize);
	
	TArray<URigMapperDefinition*> DefinitionsToLoad;

	// Retrieve the definitions to load and use (either the ones set on the node, or the ones overriden by the SKM asset user data)
	bool bSkelMeshOverride = false;
	if (TargetMesh)
	{
		LoadedUserData = Cast<URigMapperDefinitionUserData>(TargetMesh->GetAssetUserDataOfClass(URigMapperDefinitionUserData::StaticClass()));
		if (LoadedUserData)
		{
			DefinitionsToLoad = LoadedUserData->Definitions;
			bSkelMeshOverride = true;
		}
	}
	if (DefinitionsToLoad.IsEmpty())
	{
		DefinitionsToLoad = Definitions;
	}

	if (DefinitionsToLoad.IsEmpty())
	{
		if (bSkelMeshOverride)
		{
			UE_LOG(LogRigMapper, Error, TEXT("Target SkelMesh %s has Rig Mapper Definition User Data set, but this contains no definitions."), *TargetMesh->GetName())
		}
		return false;
	}
	for (int i = 0; i < DefinitionsToLoad.Num(); i++)
	{
		if (!DefinitionsToLoad[i])
		{
			if (bSkelMeshOverride)
			{
				UE_LOG(LogRigMapper, Error, TEXT("Target SkelMesh %s has Rig Mapper Definition User Data set which contains an empty RigMapper definition asset at index %d; please check that all User Data RigMapper definitions have been set to valid assets."), *TargetMesh->GetName(), i)
			}
			else
			{
				UE_LOG(LogRigMapper, Error, TEXT("Rig Mapper anim node contains an empty RigMapper definition asset at index %d; please check that all RigMapper node definitions have been set to valid assets."), i)
			}
			return false;
		}
		else
		{
			// check if the definition is validated ... if not, warn
			if (!DefinitionsToLoad[i]->IsDefinitionValidated())
			{
				if (bSkelMeshOverride)
				{
					UE_LOG(LogRigMapper, Warning, TEXT("Target SkelMesh %s has Rig Mapper Definition User Data set which contains an unvalidated RigMapper definition asset at index %d; please ensure that all User Data RigMapper definitions have been set to validated assets."), *TargetMesh->GetName(), i)
				}
				else
				{
					UE_LOG(LogRigMapper, Warning, TEXT("Rig Mapper anim node contains an unvalidated RigMapper definition asset at index %d; please ensure that all RigMapper node definitions have been set to validated assets."), i)
				}
			}
		}
	}

	// Initialize the actual RigMappers from the definitions to load
	RigMappers.Empty(DefinitionsToLoad.Num());
	IndexMaps.Empty(DefinitionsToLoad.Num() - 1);
	
	for (const URigMapperDefinition* Definition : DefinitionsToLoad)
	{
		TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = MakeShared<FacialRigMapping::FRigMapper>();
	
		if (!RigMapper->LoadDefinition(Definition))
		{
			UE_LOG(LogRigMapper, Error, TEXT("Could not load definition %s"), *Definition->GetPathName())
			RigMappers.Empty();
			return false;
		}

		if (RigMappers.Num() > 0)
		{
			IndexMaps.Add(MakeIndexMap(RigMappers.Last(), RigMapper));
		}

		RigMappers.Add(RigMapper);
	}

	// Cache a map of curve indices to bulk get current curve values for the current pose
	const TArray<FString>& InputNames = RigMappers[0]->GetInputNames();
	InputCurveMappings.Empty();
	InputCurveMappings.Reserve(InputNames.Num());
	for (int32 InputIndex = 0; InputIndex < InputNames.Num(); InputIndex++)
	{
		InputCurveMappings.Add(*InputNames[InputIndex], InputIndex);
	}

	// Cache a map of curve indices to bulk set the new curve values for the output pose
	const TArray<FString>& OutputNames = RigMappers.Last()->GetOutputNames();
	OutputCurveMappings.Empty();
	OutputCurveMappings.Reserve(OutputNames.Num());
	for (int32 OutputIndex = 0; OutputIndex < OutputNames.Num(); OutputIndex++)
	{
		const FString& CurveName = OutputNames[OutputIndex];

		// We need to cache the matching input curve index to allow lerping depending on the node's Alpha
		int32 InputIndex = InputNames.Find(CurveName);
		OutputCurveMappings.Add(*OutputNames[OutputIndex], OutputIndex, InputIndex);
	}
	
	LoadedDefinitions = MoveTemp(DefinitionsToLoad);
	return true;
}

FRigMapperIndexMap FAnimNode_RigMapper::MakeIndexMap(const TSharedPtr<FacialRigMapping::FRigMapper>& OutputRig, const TSharedPtr<FacialRigMapping::FRigMapper>& InputRig)
{
	const TArray<FString> FromOutputs = OutputRig->GetOutputNames();
	const TArray<FString> ToInputs = InputRig->GetInputNames();
	
	FRigMapperIndexMap IndexMapping;
	
	IndexMapping.Reserve(ToInputs.Num());
	for (const FString& Input : ToInputs)
	{
		IndexMapping.Add(FromOutputs.Find(Input));
	}

	return IndexMapping;
}