// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitInterfaces/IUpdate.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "HistoryCollectorTraitData.h"
#include "../HistoryCollectorTrait.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAFPoseHistoryNode.generated.h"

namespace UE::UAF
{
	
struct FUAFPoseHistoryNodeData;
	
struct FUAFPoseHistoryNode : public FUAFAnimNode
{
	FUAFPoseHistoryNode() = default;
	FUAFPoseHistoryNode(const FUAFPoseHistoryNodeData* InData, FUAFAnimGraphUpdateContext& Context);

	// FUAFAnimNode impl
	virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
	virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;

private:
	FHistoryCollectorTrait::FInstanceData InstanceData;
	
	TSharedPtr<FAnimNextHistoryCollectorPreEvaluateTask> PreEvaluateAnimOp;
	TSharedPtr<FAnimNextHistoryCollectorTask> PostEvaluateTask;
	const FUAFPoseHistoryNodeData* Data = nullptr;
};


USTRUCT(DisplayName = "Pose History")
struct FUAFPoseHistoryNodeData : public FUAFAnimNodeData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Data",  meta = (ExcludeBaseStruct))
	TInstancedStruct<FUAFAnimNodeData> ChildNode;

	// todo: this should be some sort of output binding when we build that system
	UPROPERTY(EditAnywhere, Category = "NodeData")
	FAnimNextVariableReference PoseHistory;

	// todo: this should be some sort of input binding when we build that system
	UPROPERTY(EditAnywhere, Category = "NodeData")
	FAnimNextVariableReference Trajectory;

	// Use Trait Shared Data for settings to keep feature set in sync
	UPROPERTY(EditAnywhere, Category = "NodeData")
	FAnimNextHistoryCollectorTraitSharedData Settings;

	virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;
};
	
}