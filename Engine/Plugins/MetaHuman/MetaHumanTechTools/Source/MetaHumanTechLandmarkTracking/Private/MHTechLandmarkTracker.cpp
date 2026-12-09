// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechLandmarkTracker.h"

#include "MHTechContourConfig.h"
#include "MHTechHyprsenseNode.h"
#include "MetaHumanTechLandmarkTrackingLog.h"
#include "Misc/App.h"
#include "Nodes/ImageUtilNodes.h"
#include "RHI.h"
#include "UObject/Package.h"

void UMHTechLandmarkTracker::Initialize(UMHTechTrackerModels* InTrackerAsset)
{
	FaceContourTracker = InTrackerAsset;
	TrackPipeline.Reset();
	if (FApp::CanEverRender() && !GUsingNullRHI)
	{
		TrackPipeline = MakeUnique<UE::MetaHuman::Pipeline::FPipeline>();
	}
}

void UMHTechLandmarkTracker::LoadTrackers()
{
	if (FaceContourTracker && FApp::CanEverRender() && !GUsingNullRHI)
	{
		constexpr bool bShowProgress = true;
		// Readiness comes from the tool-owned loader after all model instances are published.
		FaceContourTracker->LoadTrackers(bShowProgress,
			[](bool bTrackersLoaded)
			{
				if (!bTrackersLoaded)
				{
					UE_LOGF(LogMetaHumanTechLandmarkTracking, Warning, "Failed to load trackers");
				}
			});
	}
}

bool UMHTechLandmarkTracker::IsReady() const
{
	return FaceContourTracker && !FaceContourTracker->IsLoadingTrackers() && FaceContourTracker->CanProcess() && FaceContourTracker->AreTrackerModelsLoaded();
}

FFrameTrackingContourData UMHTechLandmarkTracker::TrackImage(const TArray<FColor>& InImageData, int32 InWidth, int32 InHeight)
{
	if (InWidth <= 0 || InHeight <= 0 || InWidth > 4096 || InHeight > 4096 || int64(InWidth) * InHeight != InImageData.Num() || !FApp::CanEverRender()
		|| GUsingNullRHI || !TrackPipeline)
	{
		return {};
	}

	FFrameTrackingContourData TrackingDataResult;

	if (!IsReady())
	{
		UE_LOGF(LogMetaHumanTechLandmarkTracking, Warning, "Face contour trackers not loaded");
		return TrackingDataResult;
	}

	TrackPipeline->Reset();
	const TSharedPtr<UE::MetaHuman::Pipeline::FFColorToUEImageNode> UEImage =
		TrackPipeline->MakeNode<UE::MetaHuman::Pipeline::FFColorToUEImageNode>("RenderTarget");
	const TSharedPtr<UE::MetaHuman::Pipeline::FMHTechHyprsenseNode> GenericTracker =
		TrackPipeline->MakeNode<UE::MetaHuman::Pipeline::FMHTechHyprsenseNode>(TEXT("GenericTracker"));

	UEImage->Samples = InImageData;
	UEImage->Width = InWidth;
	UEImage->Height = InHeight;

	bool bSetTrackersSuccessfully = GenericTracker->SetTrackers(FaceContourTracker->FullFaceTrackerModel, FaceContourTracker->FaceDetectorModel,
		FaceContourTracker->BrowsDenseTrackerModel, FaceContourTracker->EyesDenseTrackerModel, FaceContourTracker->MouthDenseTrackerModel,
		FaceContourTracker->LipzipDenseTrackerModel, FaceContourTracker->NasioLabialsDenseTrackerModel, FaceContourTracker->ChinDenseTrackerModel,
		FaceContourTracker->TeethDenseTrackerModel, FaceContourTracker->TeethConfidenceTrackerModel);

	if (!bSetTrackersSuccessfully)
	{
		// a standard pipeline 'Failed to start' error will be triggered but we display this information in the log
		// so that an unavailable or incompatible model can be diagnosed.
		UE_LOGF(LogMetaHumanTechLandmarkTracking, Error, "%ls", *GenericTracker->GetErrorMessage());
		return TrackingDataResult;
	}

	TrackPipeline->MakeConnection(UEImage, GenericTracker);

	UE::MetaHuman::Pipeline::FFrameComplete OnFrameComplete;
	UE::MetaHuman::Pipeline::FProcessComplete OnProcessComplete;

	const FString TrackingResultsPinName = GenericTracker->Name + TEXT(".Contours Out");

	OnFrameComplete.AddLambda([TrackingResultsPinName, &TrackingDataResult](const TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
		{ TrackingDataResult = InPipelineData->GetData<FFrameTrackingContourData>(TrackingResultsPinName); });

	OnProcessComplete.AddLambda(
		[this](TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
		{
			if (InPipelineData->GetExitStatus() != UE::MetaHuman::Pipeline::EPipelineExitStatus::Ok)
			{
				UE_LOGF(LogMetaHumanTechLandmarkTracking, Warning, "Tracking process failed");
			}

			TrackPipeline->Reset();
		});

	UE::MetaHuman::Pipeline::FPipelineRunParameters PipelineRunParameters;
	PipelineRunParameters.SetStartFrame(0);
	PipelineRunParameters.SetEndFrame(1);
	PipelineRunParameters.SetOnFrameComplete(OnFrameComplete);
	PipelineRunParameters.SetOnProcessComplete(OnProcessComplete);
	PipelineRunParameters.SetGpuToUse(UE::MetaHuman::Pipeline::FPipeline::PickPhysicalDevice());
	PipelineRunParameters.SetMode(UE::MetaHuman::Pipeline::EPipelineMode::PushSyncNodes);

	TrackPipeline->Run(PipelineRunParameters);

	return TrackingDataResult;
}

TMap<FString, TArray<FVector2D>> UMHTechLandmarkTracker::GetTrackingContours(const FFrameTrackingContourData& TrackingContourData) const
{
	TMap<FString, TArray<FVector2D>> TrackingPoints;
	if (CurveDataController)
	{
		constexpr bool bUpdateVisibility = true;
		CurveDataController->UpdateFromContourData(TrackingContourData, bUpdateVisibility);
		TrackingPoints = CurveDataController->GetDensePointsForVisibleCurves();
	}

	return TrackingPoints;
}

void UMHTechLandmarkTracker::InitializeContourData(int32 InWidth, int32 InHeight)
{
	// Host observation commits own undo; the viewer controller is derived, nontransactional state.
	// The shared controller retains this state; using the transient package avoids retaining the tracker through the outer.
	ContourData = NewObject<UMHTechContourState>(GetTransientPackage(), NAME_None, RF_Transient);
	CurveDataController = MakeShared<FMHTechCurveController>(ContourData);
	const FVector2D ImageSize = FVector2D(InWidth, InHeight);
	TrackingImageSize = ImageSize;

	FMHTechContourConfig Config;
	if (!Config.Load())
	{
		UE_LOGF(LogMetaHumanTechLandmarkTracking, Warning, "Unable to load tracking contour configuration from MetaHumanTrackingContent");
		return;
	}
	CurveDataController->InitializeContoursFromConfig(Config.GetDefaultContours(TrackingImageSize), Config.GetVersion());
}

void UMHTechLandmarkTracker::CancelLoadTrackers()
{
	if (FaceContourTracker)
	{
		FaceContourTracker->CancelLoadTrackers();
	}
}
