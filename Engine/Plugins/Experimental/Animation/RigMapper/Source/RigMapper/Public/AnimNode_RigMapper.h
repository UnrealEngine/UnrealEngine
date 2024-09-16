// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimNodeBase.h"

#include "CoreMinimal.h"
#include "RigMapper.h"

#include "AnimNode_RigMapper.generated.h"

class URigMapperDefinitionUserData;
class URigMapperDefinition;
struct FRigControlElement;
struct FRigCurveElement;
class UControlRig;
class USkeletalMesh;

DECLARE_STATS_GROUP(TEXT("RigMapper"), STATGROUP_RigMapper, STATCAT_Advanced);

DECLARE_CYCLE_STAT_EXTERN(TEXT("Evaluate AnimNode"), STAT_RigMapperEvaluateNode, STATGROUP_RigMapper, RIGMAPPER_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Evaluate RigMapping"), STAT_RigMapperEvaluateAllRigs, STATGROUP_RigMapper, RIGMAPPER_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Evaluate RigMapper"), STAT_RigMapperEvaluateRig, STATGROUP_RigMapper, RIGMAPPER_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Update RigMapper"), STAT_RigMapperUpdateValues, STATGROUP_RigMapper, RIGMAPPER_API);

using FRigMapperIndexMap = TArray<int32>;

/**
 * 
 */
USTRUCT(BlueprintInternalUseOnly)
struct RIGMAPPER_API FAnimNode_RigMapper : public FAnimNode_Base
{
	GENERATED_USTRUCT_BODY()
	
public:
	FAnimNode_RigMapper();
	virtual ~FAnimNode_RigMapper() override;
	
	// FAnimNode_Base interface
	virtual void OnInitializeAnimInstance(const FAnimInstanceProxy* InProxy, const UAnimInstance* InAnimInstance) override;
	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void GatherDebugData(FNodeDebugData& DebugData) override;
	virtual bool HasPreUpdate() const override { return true; }
	virtual void PreUpdate(const UAnimInstance* InAnimInstance) override;
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext & Output) override;
	void EvaluateRigMapping(FPoseContext& Output) const;
	virtual int32 GetLODThreshold() const override;
	// End of FAnimNode_Base interface

	bool InitializeRigMapping(USkeletalMesh* TargetMesh=nullptr);

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Links)
	FPoseLink SourcePose;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RigMapper, meta = (PinHiddenByDefault))
	TArray<TObjectPtr<URigMapperDefinition>> Definitions;
	
	/*
	* Max LOD that this node is allowed to run
	* For example if you have LODThreshold to be 2, it will run until LOD 2 (based on 0 index)
	* when the component LOD becomes 3, it will stop update/evaluate
	* currently transition would be issue and that has to be re-visited
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Performance, meta = (DisplayName = "LOD Threshold"))
	int32 LODThreshold = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Alpha, meta = (PinShownByDefault))
	float Alpha = 1.0f;

private:	
	static FRigMapperIndexMap MakeIndexMap(const TSharedPtr<FacialRigMapping::FRigMapper>& OutputRig, const TSharedPtr<FacialRigMapping::FRigMapper>& InputRig);
	
private:
	TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;
	TArray<TObjectPtr<URigMapperDefinition>> LoadedDefinitions;
	TObjectPtr<URigMapperDefinitionUserData> LoadedUserData;
	TArray<FRigMapperIndexMap> IndexMaps;
};
