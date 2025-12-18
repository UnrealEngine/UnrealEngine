// Copyright Epic Games, Inc. All Rights Reserved.

#include "MonoVideoIngestDevice.h"

#include "HAL/FileManager.h"
#include "Settings/CaptureManagerSettings.h"
#include "ImageUtils.h"

#include "Misc/MessageDialog.h"
#include "Utils/TakeDiscoveryExpressionParser.h"
#include "Utils/VideoDeviceThumbnailExtractor.h"
#include "Utils/CaptureExtractTimecode.h"

#include "VideoLiveLinkDeviceLog.h"

#define LOCTEXT_NAMESPACE "MonoVideoDevice"

DEFINE_LOG_CATEGORY(LogVideoLiveLinkDevice);

namespace UE::MonoVideoLiveLinkDevice::Private
{

static const TArray<FString::ElementType> Delimiters =
{
	'-',
	'_',
	'.'
};

static const TArray<FStringView> SupportedVideoFormats =
{
	TEXTVIEW("mp4"),
	TEXTVIEW("mov")
};


}

const UMonoVideoIngestDeviceSettings* UMonoVideoIngestDevice::GetSettings() const
{
	return GetDeviceSettings<UMonoVideoIngestDeviceSettings>();
}

TSubclassOf<ULiveLinkDeviceSettings> UMonoVideoIngestDevice::GetSettingsClass() const
{
	return UMonoVideoIngestDeviceSettings::StaticClass();
}

FText UMonoVideoIngestDevice::GetDisplayName() const
{
	return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth UMonoVideoIngestDevice::GetDeviceHealth() const
{
	return EDeviceHealth::Nominal;
}

FText UMonoVideoIngestDevice::GetHealthText() const
{
	return FText::FromString("Nominal");
}

void UMonoVideoIngestDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);

	const FName& PropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (GET_MEMBER_NAME_CHECKED(UMonoVideoIngestDeviceSettings, TakeDirectory) == PropertyName
		|| GET_MEMBER_NAME_CHECKED(UMonoVideoIngestDeviceSettings, VideoDiscoveryExpression) == PropertyName)
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);

		FString Path = GetSettings()->TakeDirectory.Path;
		if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
		{
			SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
		}
		else
		{
			SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
		}
	}
}

FString UMonoVideoIngestDevice::GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const
{
	if (const FString* TakePath = FullTakePaths.Find(InTakeId))
	{
		return *TakePath;
	}

	return FString();
}

void UMonoVideoIngestDevice::RunConvertAndUploadTake(const UIngestCapability_ProcessHandle* InProcessHandle, const UIngestCapability_Options* InIngestOptions)
{
	auto Task = [WeakThis = TWeakObjectPtr<UMonoVideoIngestDevice>(this),
		ProcessHandle = TStrongObjectPtr<const UIngestCapability_ProcessHandle>(InProcessHandle),
		IngestOptions = TStrongObjectPtr<const UIngestCapability_Options>(InIngestOptions)]()
		{
			TStrongObjectPtr<UMonoVideoIngestDevice> This = WeakThis.Pin();

			if (!This.IsValid())
			{
				UE_LOG(LogVideoLiveLinkDevice, Warning, TEXT("Failed to ingest take, the device has been destroyed"));
				return;
			}

			static constexpr uint32 NumberOfTasks = 2; // Convert, Upload

			using namespace UE::CaptureManager;
			TSharedPtr<FTaskProgress> TaskProgress
				= MakeShared<FTaskProgress>(NumberOfTasks, FTaskProgress::FProgressReporter::CreateLambda([WeakThis = WeakThis, ProcessHandle](double InProgress)
					{
						TStrongObjectPtr<UMonoVideoIngestDevice> This = WeakThis.Pin();

						if (!This.IsValid())
						{
							// Don't log this one, just because it's called so frequently
							return;
						}

						This->ExecuteProcessProgressReporter(ProcessHandle.Get(), InProgress);
					}));

			This->Super::IngestTake(ProcessHandle.Get(), IngestOptions.Get(), MoveTemp(TaskProgress));
		};

	UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Task), UE::Tasks::ETaskPriority::BackgroundNormal);
}

void UMonoVideoIngestDevice::RunUpdateTakeList(UIngestCapability_UpdateTakeListCallback* InCallback)
{
	RemoveAllTakes();

	FString StoragePath = GetSettings()->TakeDirectory.Path;
	int32 DirectoriesInterrogatedCount = 0;
	const int32 DirectoriesToInterrogateInOneRun = 200;

	TArray<FString> SupportedVideoFiles;
	const bool bIterationResult = IFileManager::Get().IterateDirectoryRecursively(*StoragePath, [&](const TCHAR* InFileNameOrDirectory, bool bInIsDirectory)
		{
			if (IsUpdateTakeListAbortRequested())
			{
				return false;
			}

			if (bInIsDirectory)
			{
				if (++DirectoriesInterrogatedCount > DirectoriesToInterrogateInOneRun)
				{
					return false;
				}
			}

			if (!bInIsDirectory && IsVideoFile(InFileNameOrDirectory))
			{
				SupportedVideoFiles.Add(InFileNameOrDirectory);
			}

			return true;
		});

	for (const FString& SupportedVideoFile : SupportedVideoFiles)
	{
		if (IsUpdateTakeListAbortRequested())
		{
			ExecuteUpdateTakeListCallback(InCallback, TArray<int32>());
			return;
		}

		TOptional<FTakeMetadata> TakeInfoResult = ReadTake(SupportedVideoFile);

		if (TakeInfoResult.IsSet())
		{
			int32 TakeId = AddTake(TakeInfoResult.GetValue());
			FullTakePaths.Add(TakeId, SupportedVideoFile);

			PublishEvent<FIngestCapability_TakeAddedEvent>(TakeId);
		}
	}

	ExecuteUpdateTakeListCallback(InCallback, Execute_GetTakeIdentifiers(this));
}

ELiveLinkDeviceConnectionStatus UMonoVideoIngestDevice::GetConnectionStatus_Implementation() const
{
	const UMonoVideoIngestDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->TakeDirectory.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		return ELiveLinkDeviceConnectionStatus::Connected;
	}

	return ELiveLinkDeviceConnectionStatus::Disconnected;
}

FString UMonoVideoIngestDevice::GetHardwareId_Implementation() const
{
	return FPlatformMisc::GetDeviceId();
}

bool UMonoVideoIngestDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}

bool UMonoVideoIngestDevice::Connect_Implementation()
{
	const UMonoVideoIngestDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->TakeDirectory.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
		return true;
	}

	return false;
}

bool UMonoVideoIngestDevice::Disconnect_Implementation()
{
	SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
	return true;
}

bool UMonoVideoIngestDevice::IsVideoFile(const FString& InFileNameWithExtension)
{
	FString Extension = FPaths::GetExtension(InFileNameWithExtension);

	return UE::MonoVideoLiveLinkDevice::Private::SupportedVideoFormats.Contains(Extension);
}

TOptional<FTakeMetadata> UMonoVideoIngestDevice::ReadTake(const FString& InCurrentTakeFile) const
{
	using namespace UE::CaptureManager;

	FTakeMetadata TakeMetadata;

	FFileStatData FileData = IFileManager::Get().GetStatData(*InCurrentTakeFile);

	FString FileNameFormat = GetSettings()->VideoDiscoveryExpression.Value;
	FString FileName = FPaths::GetBaseFilename(InCurrentTakeFile);

	FString SlateName;
	FString Name;
	int32 TakeNumber = INDEX_NONE;

	if (FileNameFormat != "<Auto>")
	{
		FTakeDiscoveryExpressionParser TokenParser(FileNameFormat, FileName, UE::MonoVideoLiveLinkDevice::Private::Delimiters);
		bool bParse = TokenParser.Parse();

		if (!bParse)
		{
			UE_LOG(LogVideoLiveLinkDevice, Warning, TEXT("Failed to match the specified format (%s) with the video file (%s)"), *(FileNameFormat), *InCurrentTakeFile);
			return {};
		}

		SlateName = TokenParser.GetSlateName();
		TakeNumber = TokenParser.GetTakeNumber();
		Name = TokenParser.GetName();
	}

	if (SlateName.IsEmpty())
	{
		SlateName = MoveTemp(FileName);
	}

	if (TakeNumber == INDEX_NONE)
	{
		TakeNumber = 1;
	}

	if (Name.IsEmpty())
	{
		Name = TEXT("video");
	}

	TakeMetadata.Version.Major = 4;
	TakeMetadata.Version.Minor = 1;

	TakeMetadata.Slate = MoveTemp(SlateName);
	TakeMetadata.TakeNumber = TakeNumber;

	// Create new guid
	TakeMetadata.UniqueId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	TakeMetadata.DateTime = FileData.CreationTime;
	TakeMetadata.Device.Model = TEXT("MonoVideo");
	
	FTakeMetadata::FVideo Video;
	FVideoDeviceThumbnailExtractor ThumbnailExtractor;
	TOptional<FTakeThumbnailData::FRawImage> RawImageOpt = ThumbnailExtractor.ExtractThumbnail(InCurrentTakeFile);

	if (RawImageOpt.IsSet())
	{
		TakeMetadata.Thumbnail = MoveTemp(RawImageOpt.GetValue());
	}

	Video.Name = MoveTemp(Name);
	Video.Format = FPaths::GetExtension(InCurrentTakeFile);
	Video.Path = InCurrentTakeFile;
	Video.PathType = FTakeMetadata::FVideo::EPathType::File;

	FCaptureExtractVideoInfo::FResult ExtractResult = FCaptureExtractVideoInfo::Create(Video.Path);

	if (ExtractResult.HasValue())
	{
		FCaptureExtractVideoInfo VideoFileInfo = ExtractResult.StealValue();
		FString TimecodeStartString = VideoFileInfo.GetTimecode().ToString();
		Video.TimecodeStart = TimecodeStartString;
		Video.FrameRate = static_cast<uint16>(VideoFileInfo.GetFrameRate().AsDecimal());

		switch (VideoFileInfo.GetVideoOrientation())
		{
			case EMediaOrientation::CW90:
				Video.Orientation = FTakeMetadata::FVideo::EOrientation::CW90;
				break;
			case EMediaOrientation::CW180:
				Video.Orientation = FTakeMetadata::FVideo::EOrientation::CW180;
				break;
			case EMediaOrientation::CW270:
				Video.Orientation = FTakeMetadata::FVideo::EOrientation::CW270;
				break;
			default:
				Video.Orientation = FTakeMetadata::FVideo::EOrientation::Original;
		}

		if (VideoFileInfo.ContainsAudio())
		{
			FTakeMetadata::FAudio Audio;
			Audio.Name = TEXT("audio");
			Audio.Path = InCurrentTakeFile;
			Audio.Duration = VideoFileInfo.GetAudioDurationSeconds();

			Audio.TimecodeStart = TimecodeStartString;
			Audio.TimecodeRate = static_cast<float>(Video.FrameRate);

			TakeMetadata.Audio.Add(MoveTemp(Audio));
		}
	}
	else
	{
		UE_LOG(LogVideoLiveLinkDevice, Error, TEXT("Failed to read metadata for video file \"%s\""), *FPaths::GetCleanFilename(InCurrentTakeFile));
	}

	if (!Video.TimecodeStart.IsSet())
	{
		UE_LOG(LogVideoLiveLinkDevice, Warning, TEXT("Failed to determine the timecode for the video file \"%s\"."), *FPaths::GetCleanFilename(InCurrentTakeFile));
	}

	if (FMath::IsNearlyZero(Video.FrameRate))
	{
		UE_LOG(LogVideoLiveLinkDevice, Warning, TEXT("Failed to determine frame rate for video file: \"%s\""), *FPaths::GetCleanFilename(InCurrentTakeFile));
	}

	TakeMetadata.Video.Add(Video);

	return TakeMetadata;
}

#undef LOCTEXT_NAMESPACE
