// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshImportTaskRunner.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "Async/Async.h"

FMeshImportTaskRunner::FOnMeshImportIteration& FMeshImportTaskRunner::OnMeshImportIteration()
{
	return MeshImportIterationDelegate;
}

FMeshImportTaskRunner::FOnMeshImportFinish& FMeshImportTaskRunner::OnMeshImportFinish()
{
	return MeshImportFinishDelegate;
}

FMeshImportTaskRunner::~FMeshImportTaskRunner()
{

}

void FMeshImportTaskRunner::Start(const TSharedRef<FMetaHumanCharacterBodyIdentity::FState>& InBodyState,
		const TSharedRef<FMetaHumanCharacterIdentity::FState>& InFaceState,
		const TArray<FVector3f>& InTargetVertices,
		const TArray<FVector3f>& InTargetJointRotations,
		bool bInTargetIsInAPose, 
		bool bInEstimateJointsFromMesh)
{
	// Take copy of body and face states
	BodyState = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*InBodyState);
	FaceState = MakeShared<FMetaHumanCharacterIdentity::FState>(*InFaceState);

	BodyState->OnMeshConformIteration().AddSP(AsShared(), &FMeshImportTaskRunner::OnIterationUpdate);
	
    // Start conform process in worker thread
	TWeakPtr<FMeshImportTaskRunner> WeakTaskRunnerPtr = AsWeak();
	Async(EAsyncExecution::ThreadPool, [WeakTaskRunnerPtr, InTargetVertices, InTargetJointRotations, bInTargetIsInAPose, bInEstimateJointsFromMesh]()
    {   
		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
		{
			ThisTaskRunner->bSuccess = ThisTaskRunner->BodyState->Conform(InTargetVertices, InTargetJointRotations, bInTargetIsInAPose, bInEstimateJointsFromMesh);
		}
    },
    [WeakTaskRunnerPtr]()
    {
    	// Cleanup on game thread
    	Async(EAsyncExecution::TaskGraphMainTick, [WeakTaskRunnerPtr]()
		{
    		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
    		{
    			ThisTaskRunner->MeshImportFinishDelegate.ExecuteIfBound(ThisTaskRunner->bSuccess, ThisTaskRunner->BodyState.ToSharedRef());
    		}
		});
    });

}

void FMeshImportTaskRunner::OnIterationUpdate(const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals,const TArray<FMatrix44f>& InBindPoseMatrices, int32 InIterationCount)
{
	{
		FScopeLock ScopeLock(&UpdateVerticesMutex);
		IterationBodyVerticesAndNormals = InBodyVerticesAndNormals;
		BodyState->GetNeutralJointTransforms(InBindPoseMatrices, IterationLocalJointPositions, IterationLocalJointRotations);
			
		// Update face state from body to get updated face vertex positions 
		FaceState->SetBodyJointsAndBodyFaceVertices(InBindPoseMatrices, InBodyVerticesAndNormals.Vertices);
		FaceState->SetBodyVertexNormals(InBodyVerticesAndNormals.VertexNormals, BodyState->GetNumVerticesPerLOD());
		IterationFaceVerticesAndNormals = FaceState->Evaluate();

		IterationCount = InIterationCount;
	}

	TWeakPtr<FMeshImportTaskRunner> WeakTaskRunnerPtr = AsWeak();
	Async(EAsyncExecution::TaskGraphMainTick, [WeakTaskRunnerPtr]()
	{
		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
		{
			FScopeLock ScopeLock(&ThisTaskRunner->UpdateVerticesMutex);
			constexpr float TotalIterations = 20.f;
			float Percentage = ThisTaskRunner->IterationCount / TotalIterations;
			ThisTaskRunner->MeshImportIterationDelegate.ExecuteIfBound(Percentage, ThisTaskRunner->IterationBodyVerticesAndNormals, ThisTaskRunner->IterationFaceVerticesAndNormals, ThisTaskRunner->IterationLocalJointPositions, ThisTaskRunner->IterationLocalJointRotations);
		}
	});
}
