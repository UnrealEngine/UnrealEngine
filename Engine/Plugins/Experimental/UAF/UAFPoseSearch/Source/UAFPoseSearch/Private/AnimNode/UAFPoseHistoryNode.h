// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode/IUAFAnimNodePoseHistory.h"
#include "Animation/BoneReference.h"
#include "BindableValue/UAFBindableOutputTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HistoryCollectorTraitData.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "Templates/NonNullPointer.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "Variables/AnimNextVariableReference.h"

#include "UAFPoseHistoryNode.generated.h"

namespace UE::UAF
{
	
struct FUAFPoseHistoryNodeDesc;

USTRUCT()
struct FUAFHistoryCollectorPreAnimOp : public FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFHistoryCollectorPreAnimOp)

	FUAFHistoryCollectorPreAnimOp();

	virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

	TSharedPtr<UE::PoseSearch::FGenerateTrajectoryPoseHistory> PoseHistory;
};

USTRUCT()
struct FUAFHistoryCollectorPostAnimOp : public FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFHistoryCollectorPostAnimOp)

	FUAFHistoryCollectorPostAnimOp();

	virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;
	virtual void NetSerialize(FArchive& Ar) override;

	TSharedPtr<UE::PoseSearch::FGenerateTrajectoryPoseHistory> PoseHistory;
	bool bStoreScales = false;
	float DeltaTime = 0.f;

	int32 PoseCount = 0;
	float SamplingInterval = 0.f;
	float RootBoneRecoveryTime = 0.f;
	float RootBoneTranslationRecoveryRatio = 0.f;
	float RootBoneRotationRecoveryRatio = 0.f;

	// @todo: minimize allocations
	TArray<FBoneReference> CollectedBones;
	TArray<FName> CollectedCurves;
};

struct FUAFPoseHistoryNode : public FUAFModifierAnimNode, public IUAFAnimNodePoseHistory
{
	UAF_DECLARE_ANIMNODE(FUAFPoseHistoryNode)

	explicit FUAFPoseHistoryNode(EForceInit) : FUAFModifierAnimNode(ForceInit) {}
	FUAFPoseHistoryNode(FUAFAnimGraphUpdateContext& Context, const FUAFPoseHistoryNodeDesc& InData);

	// FUAFAnimNode impl
	virtual void NetSerialize(FUAFNetArchive& NetAr) override;
	virtual void NetCollectDescriptors(FUAFNetArchive& NetAr) const override;
	virtual void PostNetSerialize(FUAFAnimGraphUpdateContext& Context) override;
	virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
	virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;

	// IUAFAnimNodePoseHistory impl
	virtual const UE::PoseSearch::IPoseHistory* GetPoseHistory() const override { return PoseHistory.Get(); }

	#if UAF_TRACE_ENABLED
    	virtual FString GetDebugName() const override;
    	virtual UStruct* GetDebugStruct() const override;
    #endif

private:
	// Points both ops at PoseHistory and installs them. A clone builds its own history, so it runs this too.
	void InitializeAnimOps();

	// A pointer rather than a reference so the EForceInit constructor can leave it uninitialized; a snapshot
	// restores it through the desc table (FUAFNetArchive::SerializeDescriptor)
	TNonNullPtr<const FUAFPoseHistoryNodeDesc> Data { EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	TSharedPtr<UE::PoseSearch::FGenerateTrajectoryPoseHistory> PoseHistory;

	FUAFHistoryCollectorPreAnimOp PreAnimOp;
	FUAFHistoryCollectorPostAnimOp PostAnimOp;
};


USTRUCT(DisplayName = "Pose History")
struct FUAFPoseHistoryNodeDesc : public FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	// This destination can remain Internal; an output binding does not imply Output scope.
	UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode, BindableStructType = "/Script/PoseSearch.PoseHistoryReference"))
	FBindableOutputStruct PoseHistory = FBindableOutputStruct(FPoseHistoryReference::StaticStruct());

	// todo: this should be some sort of input binding when we build that system
	UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
	FAnimNextVariableReference Trajectory;

	// Use Trait Shared Data for settings to keep feature set in sync
	UPROPERTY(EditAnywhere, Category = Properties)
	FAnimNextHistoryCollectorTraitSharedData Settings;

	virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
};

}
