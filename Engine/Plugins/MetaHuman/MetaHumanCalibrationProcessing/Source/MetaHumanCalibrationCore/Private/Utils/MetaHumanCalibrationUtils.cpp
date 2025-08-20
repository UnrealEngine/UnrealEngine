// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/MetaHumanCalibrationUtils.h"

#include "Misc/FileHelper.h"

#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"

#include "ImageSequenceUtils.h"
#include "ImgMediaSource.h"

namespace UE::MetaHuman
{

TOptional<FImage> GetGrayscaleImage(const FString& InFullImagePath)
{
	IImageWrapperModule& ImageWrapperModule =
		FModuleManager::Get().LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

	EImageFormat ImageFormat = ImageWrapperModule.GetImageFormatFromExtension(*InFullImagePath);
	if (ImageFormat == EImageFormat::Invalid)
	{
		return {};
	}

	TArray<uint8> RawFileData;
	if (!FFileHelper::LoadFileToArray(RawFileData, *InFullImagePath))
	{
		return {};
	}

	TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(ImageFormat);

	FImage Image;
	if (!ImageWrapperModule.DecompressImage(RawFileData.GetData(), RawFileData.Num(), Image))
	{
		return {};
	}

	Image.ChangeFormat(ERawImageFormat::G8, Image.GetGammaSpace());
	return Image;
}

TArray64<uint8> GetGrayscaleImageData(const FString& InFullImagePath)
{
	TOptional<FImage> Image = GetGrayscaleImage(InFullImagePath);
	
	if (!Image.IsSet())
	{
		return TArray64<uint8>();
	}

	return Image.GetValue().RawData;
}

TPair<TArray<FString>, TArray<FString>> FilterFramePaths(const UFootageCaptureData* InCaptureData, FFilteringPredicate InPredicate)
{
	check(InPredicate.IsBound());

	FString FirstCameraName = InCaptureData->ImageSequences[0]->GetName();
	FString SecondCameraName = InCaptureData->ImageSequences[1]->GetName();

	TArray<FString> FirstCameraImageNames;
	TArray<FString> SecondCameraImageNames;
	FImageSequenceUtils::GetImageSequenceFilesFromPath(InCaptureData->ImageSequences[0]->GetFullPath(), FirstCameraImageNames);
	FImageSequenceUtils::GetImageSequenceFilesFromPath(InCaptureData->ImageSequences[1]->GetFullPath(), SecondCameraImageNames);

	check(FirstCameraImageNames.Num() == SecondCameraImageNames.Num());

	TArray<FString> FirstCameraImagePaths;
	TArray<FString> SecondCameraImagePaths;
	for (int32 FrameIndex = 0; FrameIndex < FirstCameraImageNames.Num(); ++FrameIndex)
	{
		if (InPredicate.Execute(FrameIndex))
		{
			FString FirstCameraImagePath = FPaths::Combine(InCaptureData->ImageSequences[0]->GetFullPath(), FirstCameraImageNames[FrameIndex]);
			FString SecondCameraImagePath = FPaths::Combine(InCaptureData->ImageSequences[1]->GetFullPath(), SecondCameraImageNames[FrameIndex]);

			FirstCameraImagePaths.Add(MoveTemp(FirstCameraImagePath));
			SecondCameraImagePaths.Add(MoveTemp(SecondCameraImagePath));
		}
	}

	TPair<TArray<FString>, TArray<FString>> Output;
	Output.Key = MoveTemp(FirstCameraImagePaths);
	Output.Value = MoveTemp(SecondCameraImagePaths);

	check(Output.Key.Num() == Output.Value.Num());

	return Output;
}

TPair<TArray<FString>, TArray<FString>> FilterFramePaths(const TPair<TArray<FString>, TArray<FString>>& InImagePaths,
														 FFilteringPredicate InPredicate)
{
	const auto& [FirstCameraImagePaths, SecondCameraImagePaths] = InImagePaths;

	TArray<FString> FilteredFirstCameraPaths;
	TArray<FString> FilteredSecondCameraPaths;
	for (int32 FrameIndex = 0; FrameIndex < FirstCameraImagePaths.Num(); ++FrameIndex)
	{
		if (InPredicate.Execute(FrameIndex))
		{
			FilteredFirstCameraPaths.Add(FirstCameraImagePaths[FrameIndex]);
			FilteredSecondCameraPaths.Add(SecondCameraImagePaths[FrameIndex]);
		}
	}

	TPair<TArray<FString>, TArray<FString>> Output;
	Output.Key = MoveTemp(FilteredFirstCameraPaths);
	Output.Value = MoveTemp(FilteredSecondCameraPaths);

	check(Output.Key.Num() == Output.Value.Num());

	return Output;
}

TArray<int32> FilterFrameIndices(const TPair<TArray<FString>, TArray<FString>>& InImagePaths,
								 FFilteringPredicate InPredicate)
{
	const auto& [FirstCameraImagePaths, SecondCameraImagePaths] = InImagePaths;

	check(FirstCameraImagePaths.Num() == SecondCameraImagePaths.Num());

	TArray<int32> FrameIndices;
	for (int32 FrameIndex = 0; FrameIndex < FirstCameraImagePaths.Num(); ++FrameIndex)
	{
		if (InPredicate.Execute(FrameIndex))
		{
			FrameIndices.Add(FrameIndex);
		}
	}

	return FrameIndices;
}

void ScalePointsInPlace(TArray<FVector2D>& InPoints, float InScale)
{
	for (FVector2D& Point : InPoints)
	{
		Point = Point / InScale;
	}
}

}