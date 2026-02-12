// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/AnimNext_LODPose.h"
#include "Graph/RigUnit_AnimNextRunAnimationGraph_v2.h"
#include "Script/UAFScriptComponent.h"
#include "UAFSimplePrePhysicsGraphComponent.generated.h"

#define UE_API UAFANIMGRAPH_API

class USkeletalMeshComponent;
struct FAnimNextAnimGraph;

// Script component that can run a prephysics event to run a graph
USTRUCT()
struct FUAFSimplePrePhysicsGraphComponent : public FUAFScriptComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

private:
	static void PrePhysics(TStructView<FUAFScriptComponent> InScriptComponent, TConstStructView<FUAFScriptContextData> InContextData);

	// FUAFScriptComponent interface
	UE_API virtual void CallEventByName(TConstStructView<FUAFScriptContextData> InContextData) override;
	UE_API virtual TConstArrayView<UE::UAF::FScriptEventInfo> GetScriptEvents() override;

	// FUAFAssetInstanceComponent interface
	UE_API virtual void OnBindToInstance() override;

	// The mesh we output to
	UPROPERTY(Transient)
	TWeakObjectPtr<USkeletalMeshComponent> WeakMesh;

	// Refpose generated from the mesh
	UPROPERTY(Transient)
	FAnimNextGraphReferencePose RefPose;

	// Output pose
	UPROPERTY(Transient)
	FAnimNextGraphLODPose Pose;

	// Work data for the 'rungraph node'
	UPROPERTY(Transient)
	FAnimNextRunGraphWorkData_v2 WorkData;

	// Reference to injected graph data in variables
	FAnimNextAnimGraph* Graph = nullptr;
};

#undef UE_API