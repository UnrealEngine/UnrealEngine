// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextExecuteContext.h"
#include "Graph/AnimNextAnimGraph.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_AnimNextRunAnimationGraph_v1.generated.h"

USTRUCT()
struct FAnimNextRunGraphWorkData_v1
{
	GENERATED_BODY()

	// Weak ptr to the instance we run (ownership is with the module component)
	TWeakPtr<FAnimNextGraphInstance> WeakInstance;
};

/** Runs an animation graph */
USTRUCT(meta=(Hidden, DisplayName="Run Graph (Deprecated)", Category="Animation Graph", NodeColor="0, 1, 1", Keywords="Trait,Stack"))
struct ANIMNEXTANIMGRAPH_API FRigUnit_AnimNextRunAnimationGraph_v1 : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	void Execute();

	// Graph to run
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Input, ExportAsReference="true"))
	TObjectPtr<UAnimNextAnimationGraph> Graph;

	// Instance used to hold graph state
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Input, Output))
	FAnimNextAnimGraph Instance;

	// LOD to run the graph at. If this is -1 then the reference pose's source LOD will be used
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Input))
	int32 LOD = -1;

	// Reference pose for the graph
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Input))
	FAnimNextGraphReferencePose ReferencePose;

	// Pose result
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Output))
	FAnimNextGraphLODPose Result;

	UPROPERTY(Transient)
	FAnimNextRunGraphWorkData_v1 WorkData;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "BeginExecution", meta = (Input, Output))
	FAnimNextExecuteContext ExecuteContext;
};
