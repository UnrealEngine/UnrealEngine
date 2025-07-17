// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationPatternDetector.h"

#include "Async/ParallelFor.h"

#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"

#include "Misc/FileHelper.h"

namespace UE::MetaHuman::Private
{

TArray64<uint8> GetGrayscaleImage(const FString& InFullImagePath)
{
	IImageWrapperModule& ImageWrapperModule =
		FModuleManager::Get().LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

	EImageFormat ImageFormat = ImageWrapperModule.GetImageFormatFromExtension(*InFullImagePath);
	if (ImageFormat == EImageFormat::Invalid)
	{
		return TArray64<uint8>();
	}

	TArray<uint8> RawFileData;
	if (!FFileHelper::LoadFileToArray(RawFileData, *InFullImagePath))
	{
		return TArray64<uint8>();
	}

	TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(ImageFormat);
	ImageWrapper->SetCompressed(RawFileData.GetData(), RawFileData.Num());

	TArray64<uint8> ImageData;
	static constexpr int32 BitDepth = 8;
	ImageWrapper->GetRaw(ERGBFormat::Gray, BitDepth, ImageData);

	if (ImageData.IsEmpty())
	{
		return TArray64<uint8>();
	}

	return ImageData;
}

}

FMetaHumanCalibrationPatternDetector::FMetaHumanCalibrationPatternDetector(TWeakPtr<UE::Wrappers::FMetaHumanStereoCalibrator> InStereoCalibrator)
	: StereoCalibrator(MoveTemp(InStereoCalibrator))
{
}

void FMetaHumanCalibrationPatternDetector::DetectPatterns(const TPair<FString, FString>& InCameraNames,
														  const TPair<TArray<FString>, TArray<FString>>& InFilteredFrames,
														  float InSharpnessThreshold)
{
	using namespace UE::CaptureManager;
	using namespace UE::Wrappers;

	TMonitor<FDetectedFrames> ValidFrames;

	const FString& FirstCameraName = InCameraNames.Key;
	const FString& SecondCameraName = InCameraNames.Value;

	static constexpr int32 NumberOfThreads = 4;
	const int32 NumberOfImagesPerThread = InFilteredFrames.Key.Num() / NumberOfThreads;
	const int32 TotalNumberOfImages = InFilteredFrames.Key.Num();

	ParallelFor(NumberOfThreads, [&](int32 InChunkIndex)
	{
		int32 StartIndex = InChunkIndex * NumberOfImagesPerThread;

		if (StartIndex > TotalNumberOfImages)
		{
			return;
		}

		int32 NumberOfFrames = (StartIndex + NumberOfImagesPerThread) < TotalNumberOfImages ?
			NumberOfImagesPerThread : FMath::Min(TotalNumberOfImages - NumberOfImagesPerThread, 0);

		const int32 Left = TotalNumberOfImages - (StartIndex + NumberOfImagesPerThread);
		if (Left < NumberOfImagesPerThread)
		{
			NumberOfFrames += Left;
		}

		for (int32 Index = StartIndex; Index < StartIndex + NumberOfFrames; ++Index)
		{
			TOptional<FDetectedFrame> DetectedFrame = 
				DetectPattern_Private({ FirstCameraName, SecondCameraName }, { InFilteredFrames.Key[Index], InFilteredFrames.Value[Index] }, InSharpnessThreshold);

			if (DetectedFrame.IsSet())
			{
				TMonitor<FDetectedFrames>::FHelper Helper = DetectedFrames.Lock();
				Helper->Emplace(MoveTemp(DetectedFrame.GetValue()));
			}
		}
	});
}

void FMetaHumanCalibrationPatternDetector::DetectPattern(const TPair<FString, FString>& InCameraNames,
														 const TPair<FString, FString>& InFramePath,
														 float InSharpnessThreshold)
{
	using namespace UE::CaptureManager;

	TOptional<FDetectedFrame> DetectedFrame = DetectPattern_Private(InCameraNames, InFramePath, InSharpnessThreshold);

	if (DetectedFrame.IsSet())
	{
		TMonitor<FDetectedFrames>::FHelper Helper = DetectedFrames.Lock();
		Helper->Emplace(MoveTemp(DetectedFrame.GetValue()));
	}
}

TOptional<FMetaHumanCalibrationPatternDetector::FDetectedFrame> 
FMetaHumanCalibrationPatternDetector::DetectPattern_Private(const TPair<FString, FString>& InCameraNames,
															const TPair<FString, FString>& InFramePath,
															float InSharpnessThreshold)
{
	using namespace UE::Wrappers;
	if (TSharedPtr<FMetaHumanStereoCalibrator> StereoCalibratorShared = StereoCalibrator.Pin())
	{
		FString FirstCameraImagePath = InFramePath.Key;
		TArray64<uint8> FirstCameraImage = UE::MetaHuman::Private::GetGrayscaleImage(FirstCameraImagePath);
		if (FirstCameraImage.IsEmpty())
		{
			return {};
		}

		TArray<FVector2D> FirstCameraImageCornerPoints;
		double FirstCameraImageChessboardSharpness = 0.0;

		bool bFirstCameraDetectResult = StereoCalibratorShared->DetectPattern(InCameraNames.Key, FirstCameraImage.GetData(), FirstCameraImageCornerPoints, FirstCameraImageChessboardSharpness);

		FString SecondCameraImagePath = InFramePath.Value;
		TArray64<uint8> SecondCameraImage = UE::MetaHuman::Private::GetGrayscaleImage(SecondCameraImagePath);
		if (SecondCameraImage.IsEmpty())
		{
			return {};
		}

		TArray<FVector2D> SecondCameraImageCornerPoints;
		double SecondCameraImageChessboardSharpness = 0.0;

		bool bSecondCameraDetectResult = StereoCalibratorShared->DetectPattern(InCameraNames.Value, SecondCameraImage.GetData(), SecondCameraImageCornerPoints, SecondCameraImageChessboardSharpness);

		if (bFirstCameraDetectResult &&
			bSecondCameraDetectResult &&
			FirstCameraImageChessboardSharpness < InSharpnessThreshold &&
			SecondCameraImageChessboardSharpness < InSharpnessThreshold)
		{
			FDetectedFrame ValidFrame;
			ValidFrame.Emplace(InCameraNames.Key, FirstCameraImageCornerPoints);
			ValidFrame.Emplace(InCameraNames.Value, SecondCameraImageCornerPoints);

			return ValidFrame;
		}
	}

	return {};
}

FMetaHumanCalibrationPatternDetector::FDetectedFrames FMetaHumanCalibrationPatternDetector::GetDetectedFrames() const
{
	return DetectedFrames.GetUnsafe();
}

int32 FMetaHumanCalibrationPatternDetector::NumOfDetectedFrames() const
{
	return DetectedFrames.Lock()->Num();
}