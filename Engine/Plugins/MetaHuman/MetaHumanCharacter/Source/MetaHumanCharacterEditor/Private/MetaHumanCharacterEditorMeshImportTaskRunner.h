// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanRigEvaluatedState.h"
#include "Templates/SharedPointer.h"

class FMeshImportTaskRunner : public TSharedFromThis<FMeshImportTaskRunner, ESPMode::ThreadSafe>
{
public:
	DECLARE_DELEGATE_FiveParams(FOnMeshImportIteration, 
		float /*Percentage*/,
		const FMetaHumanRigEvaluatedState& /*BodyVerticesAndNormals*/,
		const FMetaHumanRigEvaluatedState& /*FaceVerticesAndNormals*/,
		const TArray<FVector3f>& /*LocalBodyJointPositions*/,
		const TArray<FRotator3f>& /*LocalBodyJointRotations*/)
	DECLARE_DELEGATE_TwoParams(FOnMeshImportFinish, bool /* bSuccess*/, const TSharedRef<FMetaHumanCharacterBodyIdentity::FState>& /*State*/)

public:
	FOnMeshImportIteration& OnMeshImportIteration();
	FOnMeshImportFinish& OnMeshImportFinish();
	
	static TSharedRef<FMeshImportTaskRunner> Create()
	{
		TSharedRef<FMeshImportTaskRunner> Ref = MakeShared<FMeshImportTaskRunner>();
		return Ref;
	}
	FMeshImportTaskRunner() = default;
	~FMeshImportTaskRunner();
	
	FMeshImportTaskRunner(const FMeshImportTaskRunner&) = delete;
	FMeshImportTaskRunner& operator=(const FMeshImportTaskRunner&) = delete;
	FMeshImportTaskRunner(FMeshImportTaskRunner&&) = delete;
	FMeshImportTaskRunner& operator=(FMeshImportTaskRunner&&) = delete;

	void Start(const TSharedRef<FMetaHumanCharacterBodyIdentity::FState>& InBodyState,
		const TSharedRef<FMetaHumanCharacterIdentity::FState>& InFaceState,
		const TArray<FVector3f>& InTargetVertices,
		const TArray<FVector3f>& InTargetJointRotations,
		bool bInTargetIsInAPose, 
		bool bInEstimateJointsFromMesh);

private:
	void OnIterationUpdate(const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const TArray<FMatrix44f>& InBindPoseMatrices, int32 InIterationCount);
	
private:
	FOnMeshImportIteration MeshImportIterationDelegate;
	FOnMeshImportFinish MeshImportFinishDelegate;
	
	FDelegateHandle BodyStateDelegateHandle;
	
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> BodyState;
	TSharedPtr<FMetaHumanCharacterIdentity::FState> FaceState;

	int32 IterationCount = 0;
	bool bSuccess = false;

	FCriticalSection UpdateVerticesMutex;
	FMetaHumanRigEvaluatedState IterationBodyVerticesAndNormals;
	FMetaHumanRigEvaluatedState IterationFaceVerticesAndNormals;
	TArray<FVector3f> IterationLocalJointPositions;
	TArray<FRotator3f> IterationLocalJointRotations;
};
