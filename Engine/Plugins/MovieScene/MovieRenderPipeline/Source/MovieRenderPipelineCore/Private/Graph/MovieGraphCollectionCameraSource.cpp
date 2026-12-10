// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/MovieGraphCollectionCameraSource.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "Internationalization/Text.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieSceneCommonHelpers.h"

#define LOCTEXT_NAMESPACE "MovieGraphCollectionCameraSource"

namespace UE::MovieGraph::Private
{
	/** Describes a shot for camera errors, eg "'Shot0010' (camera cut 'CameraCut_1') in job 'Job'". */
	static FText GetShotDescriptionForCameraErrors(const UMoviePipelineExecutorShot* InShot)
	{
		const UMoviePipelineExecutorJob* Job = InShot->GetTypedOuter<UMoviePipelineExecutorJob>();
		const FText JobName = FText::FromString(Job ? Job->JobName : FString());
		if (InShot->InnerName.IsEmpty() || InShot->InnerName == InShot->OuterName)
		{
			return FText::Format(LOCTEXT("RenderCameraCollections_ShotDescription", "'{0}' in job '{1}'"), FText::FromString(InShot->OuterName), JobName);
		}

		return FText::Format(LOCTEXT("RenderCameraCollections_ShotDescriptionWithCut", "'{0}' (camera cut '{1}') in job '{2}'"),
			FText::FromString(InShot->OuterName), FText::FromString(InShot->InnerName), JobName);
	}

	static FText JoinNamesForCameraErrors(const TArray<FName>& InNames)
	{
		TArray<FString> Names;
		for (const FName& Name : InNames)
		{
			Names.Add(FString::Printf(TEXT("'%s'"), *Name.ToString()));
		}

		return FText::FromString(FString::Join(Names, TEXT(", ")));
	}

	bool IsCameraHidden(const UCameraComponent* InCamera)
	{
		for (const AActor* Actor = InCamera->GetOwner(); Actor; Actor = Actor->GetParentActor())
		{
			if (Actor->IsHidden())
			{
				return true;
			}
		}

		return false;
	}

	TSharedPtr<FCollectionCameraSource> FCollectionCameraSource::Create(UMovieGraphPipeline* InPipeline, const UMoviePipelineExecutorShot* InShot, const UMovieGraphEvaluatedConfig* InEvaluatedConfig, FText& OutError)
	{
		const UMovieGraphCameraSettingNode* CameraNode = InEvaluatedConfig->GetSettingForBranch<UMovieGraphCameraSettingNode>(UMovieGraphNode::GlobalsPinName);

		if (CameraNode->GetRenderCameraCollections().IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("RenderCameraCollections_NoCollections", "Render Camera Method is Collection, but no collections are chosen on the Camera Settings node for shot {0}. Add a collection in the Collections section of the Camera Settings node."),
				GetShotDescriptionForCameraErrors(InShot));
			return nullptr;
		}

		if (CameraNode->GetEnabledRenderCameraCollections().IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("RenderCameraCollections_NoEnabledCollections", "Render Camera Method is Collection, but every collection on the Camera Settings node is disabled for shot {0}. Enable a collection in the Collections section of the Camera Settings node."),
				GetShotDescriptionForCameraErrors(InShot));
			return nullptr;
		}

		TArray<FName> MissingCollectionNames;
		const TArray<const UMovieGraphCollection*> Collections = CameraNode->FindRenderCameraCollections(InEvaluatedConfig, &MissingCollectionNames);
		if (!MissingCollectionNames.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("RenderCameraCollections_MissingCollections", "The Camera Settings node uses collection(s) {0}, which could not be found in the graph for shot {1}. Add a Collection node with that name to the graph, or remove the collection from the Camera Settings node."),
				JoinNamesForCameraErrors(MissingCollectionNames), GetShotDescriptionForCameraErrors(InShot));
			return nullptr;
		}

		TArray<UCameraComponent*> MatchedCameras;
		TArray<FString> MatchedCameraNames;
		UMovieGraphCameraSettingNode::GetCamerasInCollections(Collections, InPipeline->GetWorld(), MatchedCameras, MatchedCameraNames);
		if (MatchedCameras.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("RenderCameraCollections_NoMatchingCameras", "No cameras in the world are in the collection(s) {1} chosen on the Camera Settings node for shot {0}. A collection matches a camera through its camera actor or its camera component, and hidden cameras aren't matched. Cameras are matched when the shot is set up, so cameras that don't exist at that point (eg, Spawnable cameras that haven't spawned) can't be matched."),
				GetShotDescriptionForCameraErrors(InShot), JoinNamesForCameraErrors(CameraNode->GetEnabledRenderCameraCollections()));
			return nullptr;
		}

		UE_LOGF(LogMovieRenderPipeline, Display, "Rendering camera(s) %ls from the Camera Settings node's collections for shot '%ls'.",
			*FString::Join(MatchedCameraNames, TEXT(", ")), *InShot->OuterName);
		for (int32 Index = 0; Index < MatchedCameras.Num(); ++Index)
		{
			UE_LOGF(LogMovieRenderPipeline, Log, "  Camera '%ls' is '%ls'.", *MatchedCameraNames[Index], *MatchedCameras[Index]->GetPathName());
		}

		return MakeShared<FCollectionCameraSource>(InPipeline, MatchedCameras, MoveTemp(MatchedCameraNames));
	}

	FCollectionCameraSource::FCollectionCameraSource(UMovieGraphPipeline* InPipeline, TConstArrayView<UCameraComponent*> InCameras, TArray<FString> InCameraNames)
		: WeakPipeline(InPipeline)
		, CameraNames(MoveTemp(InCameraNames))
	{
		LastViewFrames.Init(MAX_uint64, InCameras.Num());
		Cameras.Reserve(InCameras.Num());
		for (UCameraComponent* Camera : InCameras)
		{
			Cameras.Add(Camera);
		}
	}

	void FCollectionCameraSource::OnBeginFrame(const UMovieGraphPipeline* InMoviePipeline, const FMovieGraphTimeStepData* InTimeData)
	{
		UMovieGraphPipeline* Pipeline = WeakPipeline.Get();
		if (!Pipeline || bHasReportedMissingCamera)
		{
			return;
		}

		// The cameras only have to exist on the frames that are written.
		const UMoviePipelineExecutorShot* CurrentShot = Pipeline->GetActiveShotList()[Pipeline->GetCurrentShotIndex()];
		if (CurrentShot->ShotInfo.State != EMovieRenderShotState::Rendering)
		{
			return;
		}

		// A hidden camera isn't rendered (eg, an Editor World render hides a Spawnable that is no longer spawned).
		for (int32 Index = 0; Index < Cameras.Num(); ++Index)
		{
			const UCameraComponent* Camera = Cameras[Index].Get();
			if (!Camera || IsCameraHidden(Camera))
			{
				UE_LOGF(LogMovieRenderPipeline, Error, "Camera '%ls' from the Camera Settings node's collections no longer exists, or is hidden, on frame %d of shot '%ls'. Make sure the camera exists, and isn't hidden, for the whole shot.",
					*CameraNames[Index], InTimeData ? InTimeData->ShotOutputFrameNumber : INDEX_NONE, *CurrentShot->OuterName);
				Pipeline->RequestShutdown(true);
				bHasReportedMissingCamera = true;
				return;
			}
		}
	}

	int32 FCollectionCameraSource::GetNumCameras() const
	{
		return Cameras.Num();
	}

	bool FCollectionCameraSource::GetCameraName(const int32 InCameraIndex, FString& OutCameraName) const
	{
		if (!CameraNames.IsValidIndex(InCameraIndex))
		{
			return false;
		}

		OutCameraName = CameraNames[InCameraIndex];
		return true;
	}

	bool FCollectionCameraSource::GetCameraViewActor(const int32 InCameraIndex, AActor*& OutCameraActor) const
	{
		if (!Cameras.IsValidIndex(InCameraIndex))
		{
			return false;
		}

		const UCameraComponent* Camera = Cameras[InCameraIndex].Get();
		OutCameraActor = Camera ? Camera->GetOwner() : nullptr;
		return true;
	}

	bool FCollectionCameraSource::GetCameraComponent(const int32 InCameraIndex, UCameraComponent*& OutCameraComponent) const
	{
		UCameraComponent* Camera = Cameras.IsValidIndex(InCameraIndex) ? Cameras[InCameraIndex].Get() : nullptr;
		if (!Camera)
		{
			return false;
		}

		OutCameraComponent = Camera;
		return true;
	}

	bool FCollectionCameraSource::GetCameraViewInfo(const int32 InCameraIndex, FMinimalViewInfo& OutViewInfo) const
	{
		UCameraComponent* Camera = Cameras.IsValidIndex(InCameraIndex) ? Cameras[InCameraIndex].Get() : nullptr;
		if (!Camera)
		{
			return false;
		}

		// Getting a cine camera's view advances its focus smoothing by the given time, and the view is fetched several times in a frame (for
		// each render pass and sample, and for streaming), so only the first fetch in a frame advances it.
		const bool bIsFirstViewThisFrame = (LastViewFrames[InCameraIndex] != GFrameCounter);
		LastViewFrames[InCameraIndex] = GFrameCounter;

		// The player camera manager fetches its view target's camera each frame as well, which already advances that camera.
		const UWorld* World = Camera->GetWorld();
		const APlayerController* PlayerController = World->GetFirstPlayerController();
		const APlayerCameraManager* PlayerCameraManager = PlayerController ? PlayerController->PlayerCameraManager.Get() : nullptr;
		AActor* ViewTarget = PlayerCameraManager ? PlayerCameraManager->GetViewTarget() : nullptr;
		const bool bIsAdvancedByCameraManager = ViewTarget && (ViewTarget == Camera->GetOwner()) && Camera->IsActive()
			&& (MovieSceneHelpers::CameraComponentFromActor(ViewTarget) == Camera);

		Camera->GetCameraView((bIsFirstViewThisFrame && !bIsAdvancedByCameraManager) ? World->GetDeltaSeconds() : 0.f, OutViewInfo);
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
