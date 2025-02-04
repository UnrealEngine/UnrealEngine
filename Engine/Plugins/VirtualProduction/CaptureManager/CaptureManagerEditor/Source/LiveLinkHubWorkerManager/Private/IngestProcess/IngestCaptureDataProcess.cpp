// Copyright Epic Games, Inc. All Rights Reserved.

#include "IngestCaptureDataProcess.h"

#include "HAL/PlatformFileManager.h"

#include "Utils/ParseTakeUtils.h"

#include "Utils/UnrealCalibrationParser.h"

DEFINE_LOG_CATEGORY_STATIC(LogCaptureManagerIngest, Log, All);

#define LOCTEXT_NAMESPACE "IngestCaptureDataProcess"

FString GetAssetNamePrefix(const FString& InUserId, const FString& InDefaultName, int32 InIndex)
{
	if (InUserId.IsEmpty())
	{
		return FString::Format(TEXT("{0}_{1}"), { InDefaultName, InIndex });
	}

	return FString::Format(TEXT("{0}_{1}"), { InDefaultName, InUserId });
}

TOptional<FString> GetIngestDataFileName(FString InTakeStoragePath)
{
	IFileManager& FileManager = IFileManager::Get();

	FString FileName = TEXT("");
	FileManager.IterateDirectory(*InTakeStoragePath, [&FileName](const TCHAR* InFileOrDirectoryName, bool bInIsDirectory)
	{
		if (bInIsDirectory)
		{
			return true;
		}

		if (FPaths::GetExtension(InFileOrDirectoryName) == FIngestCaptureData::Extension)
		{
			FileName = InFileOrDirectoryName;
			return false;
		}

		return true;
	});

	if (FileName.IsEmpty())
	{
		return {};
	}

	return FileName;
}

TValueOrError<FIngestProcessResult, FText> FIngestCaptureDataProcess::StartIngestProcess(const FString& InTakeStoragePath,
																						 const FString& InTakeName,
																						 const FGuid& InTakeUploadId,
																						 const FString& InIngestStorage)
{
	using namespace UE::CaptureManager;

	TOptional<FString> IngestDataFileName = GetIngestDataFileName(InTakeStoragePath);
	if (!IngestDataFileName.IsSet())
	{
		FText Message = FText::Format(LOCTEXT("StartIngestProcess_TakeFileMissing", "Ingest capture data file is not found: {0}"), 
									  FText::FromString(*InTakeStoragePath));
		UE_LOG(LogCaptureManagerIngest, Error, TEXT("%s"), *Message.ToString());
		return MakeError(MoveTemp(Message));
	}

	const FString IngestCaptureDataFilePath = IngestDataFileName.GetValue();
	
	IngestCaptureData::FParseResult IngestCaptureDataParseResult = IngestCaptureData::ParseFile(IngestCaptureDataFilePath);
	if (IngestCaptureDataParseResult.HasError())
	{
		FText Message = FText::Format(LOCTEXT("StartIngestProcess_TakeMetadataFailure", "Failed to read capture data file metadata: {0} - {1}"),
									  IngestCaptureDataParseResult.GetError(),
									  FText::FromString(*InTakeStoragePath));

		UE_LOG(LogCaptureManagerIngest, Error, TEXT("%s"), *Message.ToString());
		return MakeError(MoveTemp(Message));
	}
	
	FIngestCaptureData IngestCaptureData = IngestCaptureDataParseResult.GetValue();

	ConvertPathsToFull(InTakeStoragePath, IngestCaptureData);

	FIngestProcessResult IngestProcessResult;
	IngestProcessResult.TakeIngestPackagePath = FPaths::Combine(InIngestStorage, InTakeName + TEXT("_") + InTakeUploadId.ToString());
	IngestProcessResult.TakeIngestPackagePath.TrimStartAndEndInline();
	IngestProcessResult.TakeIngestPackagePath.ReplaceCharInline(' ', '_');
	IngestProcessResult.AssetsData.Add(PrepareAssetsData(IngestProcessResult.TakeIngestPackagePath, InTakeName, IngestCaptureData));
	
	IngestProcessResult.CaptureDataTakeInfo.Name = InTakeName;
	if (!IngestCaptureData.Videos.IsEmpty())
	{
		const FIngestCaptureData::FVideo& FirstVideo = IngestCaptureData.Videos[0];
		if (FirstVideo.FrameRate.IsSet())
		{
			IngestProcessResult.CaptureDataTakeInfo.FrameRate = FirstVideo.FrameRate.GetValue();
		}
		
		if (FirstVideo.FrameWidth.IsSet() && FirstVideo.FrameHeight.IsSet())
		{
			IngestProcessResult.CaptureDataTakeInfo.Resolution = FIntPoint(FirstVideo.FrameWidth.GetValue(), FirstVideo.FrameHeight.GetValue());
		}
		
	}
	IngestProcessResult.CaptureDataTakeInfo.DeviceModel = IngestCaptureData.DeviceModel;

	return MakeValue(MoveTemp(IngestProcessResult));

}

UE::CaptureManager::FCreateAssetsData FIngestCaptureDataProcess::PrepareAssetsData(const FString& InTakeIngestDirectory,
																				   const FString& InName,
																				   const FIngestCaptureData& InIngestCaptureData)
{
	using namespace UE::CaptureManager;

	int32 TakeId = 0;

	FCreateAssetsData CreateAssetData;

	CreateAssetData.TakeId = TakeId;
	CreateAssetData.PackagePath = InTakeIngestDirectory;

	for (int32 Index = 0; Index < InIngestCaptureData.Videos.Num(); ++Index)
	{
		FCreateAssetsData::FImageSequenceData ImageSequenceData;

		const FIngestCaptureData::FVideo& Video = InIngestCaptureData.Videos[Index];

		FString ImageSequenceNamePrefix = GetAssetNamePrefix(Video.UserId, TEXT("Video"), Index);

		ImageSequenceData.FrameRate = Video.FrameRate.IsSet() ? ParseFrameRate(Video.FrameRate.GetValue()) : FFrameRate();
		ImageSequenceData.Name = FString::Format(TEXT("{0}_MediaSource"), { ImageSequenceNamePrefix });
		ImageSequenceData.SequenceDirectory = Video.Path;
		ImageSequenceData.bTimecodePresent = Video.TimecodeStart.IsSet();
		ImageSequenceData.Timecode = Video.TimecodeStart.IsSet() ? ParseTimecode(Video.TimecodeStart.GetValue()) : FTimecode();
		ImageSequenceData.TimecodeRate = ImageSequenceData.FrameRate;

		CreateAssetData.ImageSequences.Add(ImageSequenceData);
	}

	for (int32 Index = 0; Index < InIngestCaptureData.Depths.Num(); ++Index)
	{
		const FIngestCaptureData::FVideo& Depth = InIngestCaptureData.Depths[Index];

		FString DepthSequenceNamePrefix = GetAssetNamePrefix(Depth.UserId, TEXT("Depth"), Index);

		FCreateAssetsData::FImageSequenceData DepthSequenceData;
		DepthSequenceData.FrameRate = Depth.FrameRate.IsSet() ? ParseFrameRate(Depth.FrameRate.GetValue()) : FFrameRate();
		DepthSequenceData.Name = FString::Format(TEXT("{0}_MediaSource"), { DepthSequenceNamePrefix });
		DepthSequenceData.SequenceDirectory = Depth.Path;
		DepthSequenceData.bTimecodePresent = Depth.TimecodeStart.IsSet();
		DepthSequenceData.Timecode = Depth.TimecodeStart.IsSet() ? ParseTimecode(Depth.TimecodeStart.GetValue()) : FTimecode();
		DepthSequenceData.TimecodeRate = DepthSequenceData.FrameRate;
		CreateAssetData.DepthSequences.Add(DepthSequenceData);
	}

	for (int32 Index = 0; Index < InIngestCaptureData.Audios.Num(); ++Index)
	{
		const FIngestCaptureData::FAudio& Audio = InIngestCaptureData.Audios[Index];

		FCreateAssetsData::FAudioData AudioData;

		FString AudioNamePrefix = GetAssetNamePrefix(Audio.UserId, TEXT("Audio"), Index);

		AudioData.Name = FString::Format(TEXT("{0}_SoundWave"), { AudioNamePrefix });
		AudioData.WAVFile = Audio.Path;
		AudioData.bTimecodePresent = Audio.TimecodeStart.IsSet();
		AudioData.Timecode = Audio.TimecodeStart.IsSet() ? ParseTimecode(Audio.TimecodeStart.GetValue()) : FTimecode();
		AudioData.TimecodeRate = Audio.TimecodeRate.IsSet() ? ParseFrameRate(Audio.TimecodeRate.GetValue()) : FFrameRate();

		CreateAssetData.AudioClips.Add(AudioData);
	}

	for (const FIngestCaptureData::FCalibration& Calibration : InIngestCaptureData.Calibrations)
	{
		FCreateAssetsData::FCalibrationData CalibrationData;

		FUnrealCalibrationParser::FParseResult Result = FUnrealCalibrationParser::Parse(Calibration.Path);

		if (Result.HasValue())
		{
			CalibrationData.CameraCalibrations = Result.StealValue();
		}

		CreateAssetData.Calibrations.Add(MoveTemp(CalibrationData));
	}
	
	uint32 LastDroppedFrameIndex = 0;
	uint32 FirstDroppedFrameIndex = 0;
	if (!InIngestCaptureData.Videos.IsEmpty())
	{
		for (const uint32 DroppedFrameIndex : InIngestCaptureData.Videos[0].DroppedFrames)
		{
			if (FirstDroppedFrameIndex == 0)
			{
				FirstDroppedFrameIndex = DroppedFrameIndex;
			}

			if (DroppedFrameIndex - LastDroppedFrameIndex == 1)
			{
				LastDroppedFrameIndex = DroppedFrameIndex;
			}
			else
			{
				FFrameRange Range;
				Range.StartFrame = FirstDroppedFrameIndex;
				Range.EndFrame = LastDroppedFrameIndex;
				CreateAssetData.CaptureExcludedFrames.Add(MoveTemp(Range));

				FirstDroppedFrameIndex = DroppedFrameIndex;
				LastDroppedFrameIndex = DroppedFrameIndex;
			}
		}
	}
	
	return CreateAssetData;
}

void FIngestCaptureDataProcess::ConvertPathsToFull(const FString& InTakeStoragePath, FIngestCaptureData& OutIngestCaptureData)
{
	for (FIngestCaptureData::FVideo& Video : OutIngestCaptureData.Videos)
	{
		Video.Path = FPaths::ConvertRelativePathToFull(InTakeStoragePath, Video.Path);
	}

	for (FIngestCaptureData::FVideo& Depth : OutIngestCaptureData.Depths)
	{
		Depth.Path = FPaths::ConvertRelativePathToFull(InTakeStoragePath, Depth.Path);
	}

	for (FIngestCaptureData::FAudio& Audio : OutIngestCaptureData.Audios)
	{
		Audio.Path = FPaths::ConvertRelativePathToFull(InTakeStoragePath, Audio.Path);
	}

	for (FIngestCaptureData::FCalibration& Calibration : OutIngestCaptureData.Calibrations)
	{
		Calibration.Path = FPaths::ConvertRelativePathToFull(InTakeStoragePath, Calibration.Path);
	}
}

#undef LOCTEXT_NAMESPACE