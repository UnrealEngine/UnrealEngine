// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMetaHumanRobustFeatureMatcher.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"

#include "ImageSequenceUtils.h"
#include "ImgMediaSource.h"

#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"

#include "Misc/FileHelper.h"

#include "CaptureMetadata.h"
#include "Utils/MetaHumanCalibrationUtils.h"
#include "Utils/MetaHumanCalibrationFrameResolver.h"
#include "UObject/Package.h"

#include "TakeDirectoryUtils.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanRobustFeatureMatcher, Log, All);

namespace Private
{

static TOptional<FCameraCalibration> GetCalibrationForView(const TArray<FCameraCalibration>& InCameraCalibrations,
														   TObjectPtr<UImgMediaSource> InView,
														   int32 InViewIndex)
{
	check(InView);

	UPackage* Package = InView->GetPackage();
	check(Package);

	FMetaData& MetaData = Package->GetMetaData();

	FName CameraIdTag = GET_MEMBER_NAME_CHECKED(UCaptureMetadata, CameraId);
	if (MetaData.HasValue(InView, CameraIdTag))
	{
		FString CameraId = MetaData.GetValue(InView, CameraIdTag);

		const FCameraCalibration* Found =
			InCameraCalibrations.FindByPredicate([CameraId](const FCameraCalibration& InCameraCalibration)
			{
				return InCameraCalibration.CameraId == CameraId;
			});

		if (Found)
		{
			return *Found;
		}
	}

	if (InCameraCalibrations.IsValidIndex(InViewIndex))
	{
		return InCameraCalibrations[InViewIndex];
	}

	return {};
}

}

namespace UE::MetaHuman::CalibrationDiagnostics
{

TOptional<TArray<TOptional<FBox2D>>> GetAreasOfInterest(const TArray<FMetaHumanAreaOfInterest>& InAreas)
{
	static constexpr int32 NumberOfCameras = 2;
	if (InAreas.Num() > NumberOfCameras)
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Found %d areas of interest; pass at most one per camera (%d).", InAreas.Num(), NumberOfCameras);
		return {};
	}

	TArray<TOptional<FBox2D>> Areas;
	for (int32 Index = 0; Index < InAreas.Num(); ++Index)
	{
		const FMetaHumanAreaOfInterest& Area = InAreas[Index];
		if (Area.TopLeft == Area.BottomRight)
		{
			Areas.Add({});
			continue;
		}

		if (Area.BottomRight.X <= Area.TopLeft.X || Area.BottomRight.Y <= Area.TopLeft.Y)
		{
			UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Area of interest %d is inverted: BottomRight (%ls) must be right of and below TopLeft (%ls).",
				Index, *Area.BottomRight.ToString(), *Area.TopLeft.ToString());
			return {};
		}

		Areas.Add(Area.GetBox2D());
	}

	return Areas;
}

void KeepPointsInAreasOfInterest(const TArray<TOptional<FBox2D>>& InAreas, FDetectedFeatures& InOutFeatures)
{
	const int32 NumberOfPoints = InOutFeatures.Points3d.Num();
	const int32 NumberOfCameras = InOutFeatures.CameraPoints.Num();

	const bool bParallel = InOutFeatures.Points3dReprojected.Num() == NumberOfCameras
		&& Algo::AllOf(InOutFeatures.CameraPoints, [NumberOfPoints](const FCameraPoints& InPoints) { return InPoints.Points.Num() == NumberOfPoints; })
		&& Algo::AllOf(InOutFeatures.Points3dReprojected, [NumberOfPoints](const FCameraPoints& InPoints) { return InPoints.Points.Num() == NumberOfPoints; });

	if (!ensureMsgf(bParallel, TEXT("Detected features are not one entry per point; the areas of interest are not applied.")))
	{
		return;
	}

	TBitArray<> Keep(true, NumberOfPoints);
	for (int32 CameraIndex = 0; CameraIndex < FMath::Min(InAreas.Num(), NumberOfCameras); ++CameraIndex)
	{
		if (!InAreas[CameraIndex].IsSet())
		{
			continue;
		}

		const FBox2D& Area = InAreas[CameraIndex].GetValue();
		const TArray<FVector2D>& Points = InOutFeatures.CameraPoints[CameraIndex].Points;
		for (int32 PointIndex = 0; PointIndex < NumberOfPoints; ++PointIndex)
		{
			if (!Area.IsInside(Points[PointIndex]))
			{
				Keep[PointIndex] = false;
			}
		}
	}

	auto Filter = [&Keep](auto& InOutArray)
	{
		std::remove_reference_t<decltype(InOutArray)> Kept;
		Kept.Reserve(InOutArray.Num());
		for (int32 PointIndex = 0; PointIndex < InOutArray.Num(); ++PointIndex)
		{
			if (Keep[PointIndex])
			{
				Kept.Add(InOutArray[PointIndex]);
			}
		}
		InOutArray = MoveTemp(Kept);
	};

	Filter(InOutFeatures.Points3d);
	for (int32 CameraIndex = 0; CameraIndex < NumberOfCameras; ++CameraIndex)
	{
		Filter(InOutFeatures.CameraPoints[CameraIndex].Points);
		Filter(InOutFeatures.Points3dReprojected[CameraIndex].Points);
	}
}

}

bool FDetectedFeatures::IsValid() const
{
	if (FrameIndex == INDEX_NONE || Points3d.IsEmpty() || CameraPoints.IsEmpty() || Points3dReprojected.IsEmpty())
	{
		return false;
	}

	return true;
}

UMetaHumanRobustFeatureMatcher::UMetaHumanRobustFeatureMatcher()
	: FeatureMatcher(MakeShared<UE::Wrappers::FMetaHumanRobustFeatureMatcher>())
{
}

bool UMetaHumanRobustFeatureMatcher::Init(UFootageCaptureData* InCaptureData, UMetaHumanCalibrationDiagnosticsOptions* InOptions)
{
	// Start from nothing and fill the members only once every check has passed, so any failed Init leaves the matcher
	// uninitialized rather than on the previous capture or half set up.
	StereoPairImagePaths.Reset();
	StereoPairImageSizes.Reset();
	AreasOfInterest.Reset();
	FeatureMatcher = MakeShared<UE::Wrappers::FMetaHumanRobustFeatureMatcher>();

	if (!InOptions->CameraCalibration)
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Missing Camera Calibration asset");
		return false;
	}

	if (InCaptureData->ImageSequences.Num() < 2)
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Feature matching process expects two cameras but found %d", InCaptureData->ImageSequences.Num());
		return false;
	}

	if (!(IsValid(InCaptureData->ImageSequences[0]) && IsValid(InCaptureData->ImageSequences[1])))
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Image sequences are invalid");
		return false;
	}

	TOptional<TArray<TOptional<FBox2D>>> AreasOfInterestOpt = UE::MetaHuman::CalibrationDiagnostics::GetAreasOfInterest(InOptions->AreaOfInterestsForCameras);
	if (!AreasOfInterestOpt.IsSet())
	{
		return false;
	}

	TArray<FCameraCalibration> Calibrations;
	TArray<TPair<FString, FString>> StereoReconstructionPairs;
	InOptions->CameraCalibration->ConvertToTrackerNodeCameraModels(Calibrations, StereoReconstructionPairs);

	TOptional<FMetaHumanCalibrationFrameResolver> ResolverOpt = FMetaHumanCalibrationFrameResolver::CreateFromCaptureData(InCaptureData);
	check(ResolverOpt.IsSet());

	FMetaHumanCalibrationFrameResolver Resolver = MoveTemp(ResolverOpt.GetValue());
	if (!Resolver.HasFrames())
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "No matching frames found.");
		return false;
	}

	
	static constexpr int32 ExpectedNumberOfCameras = 2;
	TMap<FString, TArray<FString>> ImagePaths;
	TMap<FString, FIntVector2> ImageSizes;
	TArray<FCameraCalibration> MatchedCalibrations;
	MatchedCalibrations.Reserve(ExpectedNumberOfCameras);

	for (int32 Index = 0; Index < ExpectedNumberOfCameras; ++Index)
	{
		UImgMediaSource* View = InCaptureData->ImageSequences[Index];

		FString CameraId = UE::MetaHuman::Image::GetCameraId(View);

		TArray<FString>& ImagePath = ImagePaths.Add(CameraId);
		Resolver.GetFramePathsForCameraIndex(Index, ImagePath);

		TOptional<FCameraCalibration> CameraCalibrationOpt = Private::GetCalibrationForView(Calibrations, View, Index);

		if (CameraCalibrationOpt.IsSet())
		{
			FCameraCalibration CameraCalibration = MoveTemp(CameraCalibrationOpt.GetValue());
			ImageSizes.Add(CameraId, FIntVector2(CameraCalibration.ImageSize.X, CameraCalibration.ImageSize.Y));

			MatchedCalibrations.Add(MoveTemp(CameraCalibration));
		}
		else
		{
			UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Could not determine calibration for the camera %ls.", *View->GetName());
			return false;
		}
	}

	if (MatchedCalibrations.Num() < ExpectedNumberOfCameras)
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Feature matching process expects 2 cameras with calibration but found %d", MatchedCalibrations.Num());
		return false;
	}

	TSharedPtr<UE::Wrappers::FMetaHumanRobustFeatureMatcher> NewFeatureMatcher = MakeShared<UE::Wrappers::FMetaHumanRobustFeatureMatcher>();
	bool bSuccess = NewFeatureMatcher->Init(MatchedCalibrations, InOptions->FeatureMatchErrorThreshold, InOptions->RatioThreshold);
	if (!bSuccess)
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Failed to initialize the feature matching process.");
		return false;
	};

	for (const FCameraCalibration& CameraCalibration : MatchedCalibrations)
	{
		NewFeatureMatcher->AddCamera(CameraCalibration.CameraId, CameraCalibration.ImageSize.X, CameraCalibration.ImageSize.Y);
	}

	StereoPairImagePaths = MoveTemp(ImagePaths);
	StereoPairImageSizes = MoveTemp(ImageSizes);
	FeatureMatcher = MoveTemp(NewFeatureMatcher);
	AreasOfInterest = MoveTemp(AreasOfInterestOpt.GetValue());

	return true;
}

bool UMetaHumanRobustFeatureMatcher::DetectFeatures(int64 InFrame)
{
	if (StereoPairImagePaths.IsEmpty())
	{
		UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Feature matcher isn't initialized");
		return false;
	}

	TArray<TArray64<uint8>> ArrayImageData;
	for (const TPair<FString, TArray<FString>>& CameraFrames : StereoPairImagePaths)
	{
		const TArray<FString>& CameraFramePaths = CameraFrames.Value;
		if (!CameraFrames.Value.IsValidIndex(InFrame))
		{
			UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Camera %ls doesn't contain the frame %lld.", *CameraFrames.Key, InFrame);
			return false;
		}

		TArray64<uint8> CameraImage = UE::MetaHuman::Image::GetGrayscaleImageData(CameraFramePaths[InFrame]);

		if (CameraImage.IsEmpty())
		{
			UE_LOGF(LogMetaHumanRobustFeatureMatcher, Error, "Image %lld for camera %ls couldn't be read.", InFrame, *CameraFrames.Key);
			return false;
		}

		ArrayImageData.Add(CameraImage);
	}
	
	TArray<const unsigned char*> ImageData;
	for (const TArray64<uint8>& ArrayImage : ArrayImageData)
	{
		ImageData.Add(ArrayImage.GetData());
	}

	return FeatureMatcher->DetectFeatures(InFrame, ImageData);
}

FDetectedFeatures UMetaHumanRobustFeatureMatcher::GetFeatures(int64 InFrame)
{
	TArray<FVector> OutPoints3d;
	TArray<TArray<FVector2D>> OutCameraPoints;
	TArray<TArray<FVector2D>> OutPoints3dReprojected;

	FDetectedFeatures DetectedFeatures;
	bool bSuccess = FeatureMatcher->GetFeatures(InFrame, OutPoints3d, OutCameraPoints, OutPoints3dReprojected);
	if (!bSuccess)
	{
		return DetectedFeatures;
	}

	DetectedFeatures.FrameIndex = InFrame;
	DetectedFeatures.Points3d = MoveTemp(OutPoints3d);

	Algo::Transform(OutCameraPoints, DetectedFeatures.CameraPoints, [](const TArray<FVector2D>& InElem)
					{
						FCameraPoints CameraPoints;
						CameraPoints.Points = InElem;
						return CameraPoints;
					});

	Algo::Transform(OutPoints3dReprojected, DetectedFeatures.Points3dReprojected, [](const TArray<FVector2D>& InElem)
					{
						FCameraPoints CameraPoints;
						CameraPoints.Points = InElem;
						return CameraPoints;
					});

	if (Algo::AnyOf(AreasOfInterest, [](const TOptional<FBox2D>& InArea) { return InArea.IsSet(); }))
	{
		UE::MetaHuman::CalibrationDiagnostics::KeepPointsInAreasOfInterest(AreasOfInterest, DetectedFeatures);
	}

	return DetectedFeatures;
}

TArray<FString> UMetaHumanRobustFeatureMatcher::GetImagePaths(const FString& InCameraName)
{
	if (TArray<FString>* Found = StereoPairImagePaths.Find(InCameraName))
	{
		return *Found;
	}

	return TArray<FString>();
}

TArray<FString> UMetaHumanRobustFeatureMatcher::GetCameraNames() const
{
	TArray<FString> CameraNames;
	StereoPairImagePaths.GenerateKeyArray(CameraNames);

	return CameraNames;
}

TArray<FIntVector2> UMetaHumanRobustFeatureMatcher::GetImageSizes() const
{
	TArray<FIntVector2> ImageSizes;

	TArray<FString> CameraNames = GetCameraNames();
	for (const FString& CameraName : CameraNames)
	{
		const FIntVector2* Found = StereoPairImageSizes.Find(CameraName);
		if (ensure(Found))
		{
			ImageSizes.Add(*Found);
		}
	}

	return ImageSizes;
}