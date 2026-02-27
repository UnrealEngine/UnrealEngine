// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshImportTaskRunner.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCharacterIdentity.h"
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

void FMeshImportTaskRunner::StartConform(const TSharedRef<FMetaHumanCharacterBodyIdentity::FState>& InBodyState,
		const TSharedRef<FMetaHumanCharacterIdentity::FState>& InFaceState,
		const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey,
		const FConformTargetParams& InConformTargetParams)
{
	TWeakPtr<FMeshImportTaskRunner> WeakTaskRunnerPtr = AsWeak();
	if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
	{
		ThisTaskRunner->bSuccess = true;
		ThisTaskRunner->bCancelled = false;
	}
	
	// Take copy of body and face states
	BodyState = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*InBodyState);
	FaceState = MakeShared<FMetaHumanCharacterIdentity::FState>(*InFaceState);
	
	// Set body state to evaluate pose
	BodyState->SetEvaluatePose(true);

	TargetMeshKey = InTargetMeshKey;
	BodyStateIterationHandle = BodyState->OnMeshConformIteration().AddSP(AsShared(), &FMeshImportTaskRunner::OnIterationUpdate);

    // Start conform process in worker thread
	Async(EAsyncExecution::ThreadPool, [WeakTaskRunnerPtr, InConformTargetParams]()
    {   
		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
		{
			if (!InConformTargetParams.BodyVertices.IsEmpty())
			{
				ThisTaskRunner->bSuccess = ThisTaskRunner->BodyState->ConformTarget(InConformTargetParams);

				if (ThisTaskRunner->bSuccess)
				{
					const FMetaHumanRigEvaluatedState VerticesAndVertexNormals = ThisTaskRunner->BodyState->GetVerticesAndVertexNormals();			
					ThisTaskRunner->FaceState->SetBodyJointsAndBodyFaceVertices(ThisTaskRunner->BodyState->CopyComponentPose(), VerticesAndVertexNormals.Vertices);
					ThisTaskRunner->FaceState->SetBodyVertexNormals(VerticesAndVertexNormals.VertexNormals, ThisTaskRunner->BodyState->GetNumVerticesPerLOD());
					
					FFitToTargetOptions Options;
					Options.AlignmentOptions = EAlignmentOptions::None;
					ThisTaskRunner->FaceState->FitFromBodyVertices(VerticesAndVertexNormals.Vertices, Options);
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

				FFitToTargetOptions HeadFitToTargetOptions;
				ThisTaskRunner->bSuccess &= ThisTaskRunner->FaceState->FitToTarget(HeadParts, HeadFitToTargetOptions);
			}
		}
    },
    [WeakTaskRunnerPtr]()
    {
    	// Cleanup on game thread
    	Async(EAsyncExecution::TaskGraphMainTick, [WeakTaskRunnerPtr]()
		{
			OnProcessComplete(WeakTaskRunnerPtr);
		});
    });

}

void FMeshImportTaskRunner::StartRefineVertices(const TSharedRef<FMetaHumanCharacterBodyIdentity::FState>& InBodyState,
	const TSharedRef<FMetaHumanCharacterIdentity::FState>& InFaceState, 
	const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey,
	const FRefinementTargetParams& InRefinementTargetParams)
{
	TWeakPtr<FMeshImportTaskRunner> WeakTaskRunnerPtr = AsWeak();
	if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
	{
		ThisTaskRunner->bSuccess = true;
		ThisTaskRunner->bCancelled = false;
	}
	
	// Take copy of body and face states
	BodyState = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*InBodyState);
	FaceState = MakeShared<FMetaHumanCharacterIdentity::FState>(*InFaceState);
	
	// Set body state to evaluate pose
	BodyState->SetEvaluatePose(true);
	
	TargetMeshKey = InTargetMeshKey;
	
	// Start refine vertices process in worker thread
	Async(EAsyncExecution::ThreadPool, [WeakTaskRunnerPtr, InRefinementTargetParams]()
    {   
		if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = WeakTaskRunnerPtr.Pin())
		{
			if (!InRefinementTargetParams.BodyVertices.IsEmpty())
			{
				ThisTaskRunner->bSuccess = ThisTaskRunner->BodyState->RefineVerticesToTarget(InRefinementTargetParams);

				if (ThisTaskRunner->bSuccess)
				{
					// Update face state from body
					const FMetaHumanRigEvaluatedState VerticesAndVertexNormals = ThisTaskRunner->BodyState->GetVerticesAndVertexNormals();
					FFitToTargetOptions Options;
					Options.AlignmentOptions = EAlignmentOptions::None;
					ThisTaskRunner->FaceState->SetBodyJointsAndBodyFaceVertices(ThisTaskRunner->BodyState->CopyComponentPose(), VerticesAndVertexNormals.Vertices);
					ThisTaskRunner->FaceState->SetBodyVertexNormals(VerticesAndVertexNormals.VertexNormals, ThisTaskRunner->BodyState->GetNumVerticesPerLOD());
					ThisTaskRunner->FaceState->FitFromBodyVertices(VerticesAndVertexNormals.Vertices, Options);
				}
			}
		}
    },
    [WeakTaskRunnerPtr]()
    {
    	// Cleanup on game thread
    	Async(EAsyncExecution::TaskGraphMainTick, [WeakTaskRunnerPtr]()
		{
    		OnProcessComplete(WeakTaskRunnerPtr);
		});
    });

}

void FMeshImportTaskRunner::CancelUpdates()
{
	if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = AsWeak().Pin())
	{
		ThisTaskRunner->bCancelled = true;
	}
}

void FMeshImportTaskRunner::OnIterationUpdate(const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals,const TArray<FMatrix44f>& InBindPoseMatrices, int32 InIterationCount, bool bIsFaceIteration)
{
	if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = AsWeak().Pin())
	{
		if (ThisTaskRunner->bCancelled)
		{
			return;
		}
	}
	
	{
		FScopeLock ScopeLock(&UpdateVerticesMutex);
		IterationBodyVerticesAndNormals = InBodyVerticesAndNormals;
		BodyState->GetNeutralJointTransforms(InBindPoseMatrices, IterationLocalJointPositions, IterationLocalJointRotations);

		// Update face state from body
		FFitToTargetOptions Options;
		Options.AlignmentOptions = EAlignmentOptions::None;
		FaceState->SetBodyJointsAndBodyFaceVertices(InBindPoseMatrices, IterationBodyVerticesAndNormals.Vertices);
		FaceState->SetBodyVertexNormals(IterationBodyVerticesAndNormals.VertexNormals, BodyState->GetNumVerticesPerLOD());

		bool bFitFace = bIsFaceIteration;
		if (!bIsFaceIteration)
		{
			constexpr int32 bodyIterationFaceFitIterationThreshold = 5; // No need to face fit every iteration when updating body 
			bFitFace = (InIterationCount > 0) && (InIterationCount % bodyIterationFaceFitIterationThreshold == 0);
		}

		if (bFitFace)
		{
			FaceState->FitFromBodyVertices(IterationBodyVerticesAndNormals.Vertices, Options);
		}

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

void FMeshImportTaskRunner::OnProcessComplete(const TWeakPtr<FMeshImportTaskRunner>& TaskRunnerWeakPtr)
{
	if (TSharedPtr<FMeshImportTaskRunner> ThisTaskRunner = TaskRunnerWeakPtr.Pin())
	{
		if (ThisTaskRunner->bCancelled)
		{
			ThisTaskRunner->bSuccess = false;
		}
		
		ThisTaskRunner->MeshImportFinishDelegate.ExecuteIfBound(ThisTaskRunner->bSuccess, 
			ThisTaskRunner->BodyState.ToSharedRef(), 
			ThisTaskRunner->FaceState.ToSharedRef(), 
			ThisTaskRunner->TargetMeshKey);
		
		if (ThisTaskRunner->BodyStateIterationHandle.IsValid())
		{
			ThisTaskRunner->BodyState->OnMeshConformIteration().Remove(ThisTaskRunner->BodyStateIterationHandle);	
		}
	}
}
