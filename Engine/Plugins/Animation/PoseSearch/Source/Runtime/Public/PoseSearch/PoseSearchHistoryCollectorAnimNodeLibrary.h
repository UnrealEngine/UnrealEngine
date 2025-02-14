// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimExecutionContext.h"
#include "Animation/AnimNodeReference.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "PoseSearchHistoryCollectorAnimNodeLibrary.generated.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
struct FPoseSearchQueryTrajectory;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
struct FTransformTrajectory;
struct FAnimNode_PoseSearchHistoryCollector;

USTRUCT(BlueprintType)
struct FPoseSearchHistoryCollectorAnimNodeReference : public FAnimNodeReference
{
	GENERATED_BODY()

	typedef FAnimNode_PoseSearchHistoryCollector FInternalNodeType;
};

// Exposes operations that can be run on a Pose History node via Anim Node Functions such as "On Become Relevant" and "On Update".
UCLASS()
class POSESEARCH_API UPoseSearchHistoryCollectorAnimNodeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Get a Pose History node context from an anim node context */
	UFUNCTION(BlueprintCallable, Category = "Animation|PoseHistory", meta = (BlueprintThreadSafe, ExpandEnumAsExecs = "Result"))
	static FPoseSearchHistoryCollectorAnimNodeReference ConvertToPoseHistoryNode(const FAnimNodeReference& Node, EAnimNodeReferenceConversionResult& Result);

	/** Get a Pose History node context from an anim node context (pure) */
	UFUNCTION(BlueprintPure, Category = "Animation|PoseHistory", meta = (BlueprintThreadSafe, DisplayName = "Convert to Pose History Node"))
	static void ConvertToPoseHistoryNodePure(const FAnimNodeReference& Node, FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, bool& Result);

	UFUNCTION(BlueprintPure, Category = "Animation|PoseHistory", meta = (BlueprintThreadSafe, DisplayName = "Get Pose History Node Trajectory"))
	static void GetPoseHistoryNodeTransformTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, FTransformTrajectory& Trajectory);

	UFUNCTION(BlueprintCallable, Category = "Animation|PoseHistory", meta = (BlueprintThreadSafe, DisplayName = "Set Pose History Node Trajectory"))
	static void SetPoseHistoryNodeTransformTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, const FTransformTrajectory& Trajectory);
	
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	
	UE_DEPRECATED(5.6, "Please use GetPoseHistoryNodeTrajectory that takes in FTransformTrajectory instead")
	static void GetPoseHistoryNodeTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, FPoseSearchQueryTrajectory& Trajectory);
	
	UE_DEPRECATED(5.6, "Please use GetPoseHistoryNodeTrajectory that takes in FTransformTrajectory instead")
	static void SetPoseHistoryNodeTrajectory(const FPoseSearchHistoryCollectorAnimNodeReference& PoseSearchHistoryCollectorNode, const FPoseSearchQueryTrajectory& Trajectory);
	
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};