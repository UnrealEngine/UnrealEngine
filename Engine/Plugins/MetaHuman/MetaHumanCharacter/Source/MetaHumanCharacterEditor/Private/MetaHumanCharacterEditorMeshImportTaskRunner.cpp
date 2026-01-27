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
		const FConformTargetParams& InConformTargetParams)
{
	// Take copy of body and face states
	BodyState = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*InBodyState);
	FaceState = MakeShared<FMetaHumanCharacterIdentity::FState>(*InFaceState);

	BodyState->OnMeshConformIteration().AddSP(AsShared(), &FMeshImportTaskRunner::OnIterationUpdate);
	
    // Start conform process in worker thread
	TWeakPtr<FMeshImportTaskRunner> WeakTaskRunnerPtr = AsWeak();
	Async(EAsyncExecution::ThreadPool, [WeakTaskRunnerPtr, InConformTargetParams]()
    {   
		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
		{
			ThisTaskRunner->bSuccess = true;
			if (!InConformTargetParams.BodyVertices.IsEmpty())
			{
				ThisTaskRunner->bSuccess = ThisTaskRunner->BodyState->ConformTarget(InConformTargetParams);

				if (ThisTaskRunner->bSuccess)
				{
					// Update face state from body			
					const FMetaHumanRigEvaluatedState VerticesAndVertexNormals = ThisTaskRunner->BodyState->GetVerticesAndVertexNormals();			
					ThisTaskRunner->FaceState->SetBodyJointsAndBodyFaceVertices(ThisTaskRunner->BodyState->CopyBindPose(), VerticesAndVertexNormals.Vertices);
					ThisTaskRunner->FaceState->SetBodyVertexNormals(VerticesAndVertexNormals.VertexNormals, ThisTaskRunner->BodyState->GetNumVerticesPerLOD());
					ThisTaskRunner->FaceState->Evaluate();
				}
			}

			if (!InConformTargetParams.HeadVertices.IsEmpty())
			{
				constexpr int32 HeadMeshIndex = 0;
				constexpr int32 LeftEyeMeshIndex = 3;
				constexpr int32 RightEyeMeshIndex = 4;
				constexpr int32 TeethMeshIndex = 1;
				
				TMap<int32, TArray<FVector3f>> HeadParts;
				HeadParts.Add(HeadMeshIndex, InConformTargetParams.HeadVertices);

				if (!InConformTargetParams.LeftEyeVertices.IsEmpty())
				{
					HeadParts.Add(LeftEyeMeshIndex, InConformTargetParams.LeftEyeVertices);
				}
				if (!InConformTargetParams.RightEyeVertices.IsEmpty())
				{
					HeadParts.Add(RightEyeMeshIndex, InConformTargetParams.RightEyeVertices);
				}
				if (!InConformTargetParams.TeethVertices.IsEmpty())
				{
					HeadParts.Add(TeethMeshIndex, InConformTargetParams.TeethVertices);
				}

				ThisTaskRunner->bSuccess &= ThisTaskRunner->FaceState->FitToTarget(HeadParts, InConformTargetParams.HeadFitToTargetOptions);
			}
		}
    },
    [WeakTaskRunnerPtr]()
    {
    	// Cleanup on game thread
    	Async(EAsyncExecution::TaskGraphMainTick, [WeakTaskRunnerPtr]()
		{
    		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
    		{
    			ThisTaskRunner->MeshImportFinishDelegate.ExecuteIfBound(ThisTaskRunner->bSuccess, ThisTaskRunner->BodyState.ToSharedRef(), ThisTaskRunner->FaceState.ToSharedRef());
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
