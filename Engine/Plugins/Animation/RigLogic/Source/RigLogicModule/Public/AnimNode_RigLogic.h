// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DNAReader.h"
#include "RigInstance.h"
#include "RigLogic.h"

#include "Animation/AnimNodeBase.h"
#include "Animation/SmartName.h"

#include "AnimNode_RigLogic.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogRigLogicAnimNode, Log, All);

struct FSharedRigRuntimeContext;
struct FDNAIndexMapping;

USTRUCT(BlueprintInternalUseOnly)
struct RIGLOGICMODULE_API FAnimNode_RigLogic : public FAnimNode_Base
{
public:
	GENERATED_USTRUCT_BODY()

	FAnimNode_RigLogic();
	~FAnimNode_RigLogic();

	void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	void Evaluate_AnyThread(FPoseContext& Output) override;
	void GatherDebugData(FNodeDebugData& DebugData) override;
	int32 GetLODThreshold() const override { return LODThreshold; }

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Links)
	FPoseLink AnimSequence;

	/*
	 * Since the order of anim curves may change even on a frame by frame basis, it is not safe to cache and
	 * rely on cached indices by default, but if the blueprints feeding anim curves into RigLogic are set up
	 * in a controlled manner, such that no such runtime changes are expected to the order or number of anim
	 * curves, caching may improve the performance of the node, especially in low-LOD evaluations.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = RigLogic)
	bool CacheAnimCurveNames = false;

private:
	using FCachedIndexedCurve = TBaseBlendedCurve<FDefaultAllocator, UE::Anim::FCurveElementIndexed>;

private:
	void CacheVariableJointAttributes(const FBoneContainer& RequiredBones);
	void CacheDriverJoints(const FBoneContainer& RequiredBones);
	void CachePoseCurvesToRigLogicControlsMap(const FPoseContext& InputContext, const FCachedIndexedCurve& IndexedCurves, TArray<int32>& Indices);
	void UpdateRawControls(const FPoseContext& InputContext);
	void UpdateRawControlsCached(const FPoseContext& InputContext);
	void UpdateSparseDriverJointDrivenControlCurves(const FPoseContext& InputContext);
	void UpdateDenseDriverJointDrivenControlCurves(const FPoseContext& InputContext);
	void UpdateNeuralNetworkMaskCurves(const FPoseContext& InputContext);
	void UpdateNeuralNetworkMaskCurvesCached(const FPoseContext& InputContext);
	void UpdateControlCurves(const FPoseContext& InputContext);
	void CalculateRigLogic();
	void UpdateJoints(FPoseContext& OutputContext);
	void UpdateBlendShapeCurves(FPoseContext& OutputContext);
	void UpdateAnimMapCurves(FPoseContext& OutputContext);

private:
	struct FJointCompactPoseBoneMapping
	{
		uint16 JointIndex;
		FCompactPoseBoneIndex CompactPoseBoneIndex;
	};

	struct FCompactPoseBoneControlAttributeMapping
	{
		FCompactPoseBoneIndex CompactPoseBoneIndex;
		int32 DNAJointIndex;
		int32 RotationX;
		int32 RotationY;
		int32 RotationZ;
		int32 RotationW;
	};

	struct FCachedJointMapping
	{
		TArray<FJointCompactPoseBoneMapping> JointsMapDNAIndicesToCompactPoseBoneIndices;
		TArray<FCompactPoseBoneControlAttributeMapping> SparseDriverJointsToControlAttributesMap;
		TArray<FCompactPoseBoneControlAttributeMapping> DenseDriverJointsToControlAttributesMap;
		int32 BoneCount = -1;
	};

	struct FCurveElementControlAttributeMapping
	{
		TArray<int32> RawControlIndices;
		TArray<int32> NeuralNetworkMaskIndices;
	};

private:
	/*
	 * Max LOD level that post-process AnimBPs are evaluated.
	 * For example if you have the threshold set to 2, it will evaluate until including LOD 2 (based on 0 index). In case the LOD level gets set to 3, it will stop evaluating the post-process AnimBP.
	 * Setting it to -1 will always evaluate it and disable LODing.
	 */
	UPROPERTY(EditAnywhere, Category = RigLogic, meta = (PinHiddenByDefault))
	int32 LODThreshold = INDEX_NONE;

private:
	TSharedPtr<FSharedRigRuntimeContext> LocalRigRuntimeContext;
	TSharedPtr<FDNAIndexMapping> LocalDNAIndexMapping;
	FRigInstance* RigInstance;
	TArray<FCachedJointMapping> LocalJointMappingsPerLOD;
	TArray<FCurveElementControlAttributeMapping> PoseCurvesToRigLogicControlsMap;
};
