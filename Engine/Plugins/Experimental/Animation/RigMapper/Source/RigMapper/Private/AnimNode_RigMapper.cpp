// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode_RigMapper.h"

#include "UObject/SoftObjectPath.h"
#include "RigMapperDefinition.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstanceProxy.h"

DEFINE_STAT(STAT_RigMapperEvaluateNode);
DEFINE_STAT(STAT_RigMapperEvaluateRig);
DEFINE_STAT(STAT_RigMapperEvaluateAllRigs);
DEFINE_STAT(STAT_RigMapperUpdateValues);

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
	
	bool bReInit = false;
	TArray<TObjectPtr<URigMapperDefinition>>* DefinitionsToCheck = &Definitions;

	if (LoadedUserData)
	{
		DefinitionsToCheck = &LoadedUserData->Definitions;
	}

	check(DefinitionsToCheck);
	
	if (DefinitionsToCheck->Num() != LoadedDefinitions.Num())
	{
		bReInit = true;
	}
	else
	{
		for (int32 DefinitionIndex = 0; DefinitionIndex < DefinitionsToCheck->Num(); DefinitionIndex++)
		{
			if ((*DefinitionsToCheck)[DefinitionIndex] != LoadedDefinitions[DefinitionIndex])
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
	
	for (int i = 0; i < RigMappers.Num(); i++)
	{
		const TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = RigMappers[i];
		RigMapper->SetDirty();

		// Set first rig mapper's input values from current pose
		if (i == 0)
		{
			SCOPE_CYCLE_COUNTER(STAT_RigMapperUpdateValues);
			
			const TArray<FString>& InputNames = RigMapper->GetInputNames();
			for (int n = 0; n < InputNames.Num(); n++)
			{
				RigMapper->SetDirectValue(n, Output.Curve.Get(*InputNames[n]));
			}
		}
		else
		{
			// Other RigMappers: Link/Map prev rig mapper outputs to current inputs
			check(IndexMaps.IsValidIndex(i - 1))
			const FRigMapperIndexMap& IndexMapping = IndexMaps[i - 1];

			// Get output values from previous rig mapper
			TArray<double> PrevOutputValuesInOrder;
			{
				SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateRig);
				PrevOutputValuesInOrder = RigMappers[i - 1]->GetOutputValuesInOrder();
			}

			// Set input values for current rig mapper
			{
				SCOPE_CYCLE_COUNTER(STAT_RigMapperUpdateValues);
				
				for (int32 n = 0; n < IndexMapping.Num(); n++)
				{
					if (const int32 Index = IndexMapping[n]; Index != INDEX_NONE)
					{
						RigMapper->SetDirectValue(n, PrevOutputValuesInOrder[Index]);
					}
				}
			}
		}
	}

	// Set current pose from last rig mapper's output values 
	if (!RigMappers.IsEmpty())
	{
		TMap<FString, double> OutputValues;
		{
			SCOPE_CYCLE_COUNTER(STAT_RigMapperEvaluateRig);
			OutputValues = RigMappers.Last()->GetOutputValues();
		}
		
		for (const TPair<FString, double>& OutputValue : OutputValues)
		{
			const float Value = FMath::Lerp(Output.Curve.Get(*OutputValue.Key), OutputValue.Value, Alpha);
			Output.Curve.Set(*OutputValue.Key, Value);
		}
	}
}

int32 FAnimNode_RigMapper::GetLODThreshold() const
{
	return LODThreshold;
}

bool FAnimNode_RigMapper::InitializeRigMapping(USkeletalMesh* TargetMesh)
{
	TArray<URigMapperDefinition*> DefinitionsToLoad;

	if (TargetMesh)
	{
		LoadedUserData = Cast<URigMapperDefinitionUserData>(TargetMesh->GetAssetUserDataOfClass(URigMapperDefinitionUserData::StaticClass()));
		if (LoadedUserData)
		{
			DefinitionsToLoad = LoadedUserData->Definitions;
		}
	}
	if (DefinitionsToLoad.IsEmpty())
	{
		DefinitionsToLoad = Definitions;
	}

	if (DefinitionsToLoad.IsEmpty())
	{
		return false;
	}
	for (int i = 0; i < DefinitionsToLoad.Num(); i++)
	{
		if (!DefinitionsToLoad[i])
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid definition at index %d"), i)
			return false;
		}
	}
	RigMappers.Empty(DefinitionsToLoad.Num());
	IndexMaps.Empty(DefinitionsToLoad.Num() - 1);
	
	for (const URigMapperDefinition* Definition : DefinitionsToLoad)
	{
		TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = MakeShared<FacialRigMapping::FRigMapper>();
	
		if (!RigMapper->LoadDefinition(Definition))
		{
			UE_LOG(LogTemp, Error, TEXT("Could not load definition %s"), *Definition->GetPathName())
			RigMappers.Empty();
			return false;
		}

		if (RigMappers.Num() > 0)
		{
			IndexMaps.Add(MakeIndexMap(RigMappers.Last(), RigMapper));
		}

		RigMappers.Add(RigMapper);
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