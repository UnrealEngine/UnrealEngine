// Copyright Epic Games, Inc. All Rights Reserved.

#include "MonoVideoLiveLinkDevice.h"

#include "HAL/FileManager.h"
#include "Settings/CaptureManagerSettings.h"

#include "CaptureManagerMediaRWModule.h"

#include "Utils/MonoVideoDeviceTokenParser.h"

#include "MonoVideoLiveLinkDeviceLog.h"

DEFINE_LOG_CATEGORY(LogMonoVideoLiveLinkDevice);

namespace UE::MonoVideoLiveLinkDevice::Private
{
static const TArray<FStringView> SupportedVideoFormats =
{
	TEXTVIEW("mp4"),
	TEXTVIEW("mov")
};


FMediaRWManager& GetMediaRWManager()
{
	return FModuleManager::LoadModuleChecked<FCaptureManagerMediaRWModule>("CaptureManagerMediaRW").Get();
}
}

const UMonoVideoLiveLinkDeviceSettings* UMonoVideoLiveLinkDevice::GetSettings() const
{
	return CastChecked<UMonoVideoLiveLinkDeviceSettings>(Settings);
}

TSubclassOf<ULiveLinkDeviceSettings> UMonoVideoLiveLinkDevice::StaticGetSettingsClass() const
{
	return UMonoVideoLiveLinkDeviceSettings::StaticClass();
}

FText UMonoVideoLiveLinkDevice::GetDisplayName() const
{
	return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth UMonoVideoLiveLinkDevice::GetDeviceHealth() const
{
	return EDeviceHealth::Nominal;
}

FText UMonoVideoLiveLinkDevice::GetHealthText() const
{
	return FText::FromString("Nominal");
}

void UMonoVideoLiveLinkDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);

	if (GET_MEMBER_NAME_CHECKED(UMonoVideoLiveLinkDeviceSettings, StoragePath) == InPropertyChangedEvent.GetMemberPropertyName())
	{
		FString Path = GetSettings()->StoragePath.Path;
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

FString UMonoVideoLiveLinkDevice::GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const
{
	if (const FString* TakePath = FullTakePaths.Find(InTakeId))
	{
		return *TakePath;
	}

	return FString();
}

void UMonoVideoLiveLinkDevice::RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions)
{
	AsyncTask(ENamedThreads::AnyThread, [this,
			  TakeId = InTakeId,
			  IngestOptions = InIngestOptions]()
	{
		static constexpr uint32 NumberOfTasks = 2; // Convert, Upload

		using namespace UE::CaptureManager;
		TSharedPtr<FTaskProgress> TaskProgress
			= MakeShared<FTaskProgress>(NumberOfTasks, FTaskProgress::FProgressReporter::CreateLambda([this, TakeId](double InProgress)
		{
			ExecuteProcessProgressReporter(TakeId, InProgress);
		}));

		Super::IngestTake(TakeId, IngestOptions, MoveTemp(TaskProgress));
	});
}

void UMonoVideoLiveLinkDevice::UpdateTakeList_Implementation()
{
	RemoveAllTakes();

	FString StoragePath = GetSettings()->StoragePath.Path;

	TArray<FString> SupportedVideoFiles;
	const bool bIterationResult = IFileManager::Get().IterateDirectoryRecursively(*StoragePath, [&](const TCHAR* InFileNameOrDirectory, bool bInIsDirectory)
	{
		if (!bInIsDirectory && IsVideoFile(InFileNameOrDirectory))
		{			
			SupportedVideoFiles.Add(InFileNameOrDirectory);
		}

		return true;
	});

	for (const FString& SupportedVideoFile : SupportedVideoFiles)
	{
		TOptional<FTakeMetadata> TakeInfoResult = ReadTake(SupportedVideoFile);

		if (TakeInfoResult.IsSet())
		{
			int32 TakeId = AddTake(TakeInfoResult.GetValue());
			FullTakePaths.Add(TakeId, SupportedVideoFile);
		}
	}

	ExecuteUpdateTakeListCallback(Execute_GetTakeIdentifiers(this));
}

ELiveLinkDeviceConnectionStatus UMonoVideoLiveLinkDevice::GetConnectionStatus_Implementation() const
{
	const UMonoVideoLiveLinkDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		return ELiveLinkDeviceConnectionStatus::Connected;
	}

	return ELiveLinkDeviceConnectionStatus::Disconnected;
}

FString UMonoVideoLiveLinkDevice::GetHardwareId_Implementation() const
{
	return FPlatformMisc::GetDeviceId();
}

bool UMonoVideoLiveLinkDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}

bool UMonoVideoLiveLinkDevice::Connect_Implementation()
{
	const UMonoVideoLiveLinkDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
		return true;
	}

	return false;
}

bool UMonoVideoLiveLinkDevice::Disconnect_Implementation()
{
	SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
	return true;
}

bool UMonoVideoLiveLinkDevice::IsVideoFile(const FString& InFileNameWithExtension)
{
	FString Extension = FPaths::GetExtension(InFileNameWithExtension);

	return UE::MonoVideoLiveLinkDevice::Private::SupportedVideoFormats.Contains(Extension);
}

TOptional<FTakeMetadata> UMonoVideoLiveLinkDevice::ReadTake(const FString& InCurrentTakeFile) const
{
	using namespace UE::CaptureManager;

	FMediaRWManager& MediaManager = UE::MonoVideoLiveLinkDevice::Private::GetMediaRWManager();

	FTakeMetadata TakeMetadata;

	FFileStatData FileData = IFileManager::Get().GetStatData(*InCurrentTakeFile);

	FString FileNameFormat = GetSettings()->FileNameFormat;
	FString FileName = FPaths::GetBaseFilename(InCurrentTakeFile);

	FString SlateName;
	FString UserId;
	int32 TakeNumber = INDEX_NONE;

	if (!FileNameFormat.IsEmpty())
	{
		FMonoVideoDeviceTokenParser TokenParser(FileNameFormat, FileName);
		bool bParse = TokenParser.Parse();

		if (!bParse)
		{
			UE_LOG(LogMonoVideoLiveLinkDevice, Warning, TEXT("Failed to match the specified format (%s) with the video file (%s)"), *(FileNameFormat), *InCurrentTakeFile);
			return {};
		}

		SlateName = TokenParser.GetSlateName();
		TakeNumber = TokenParser.GetTakeNumber();
		UserId = TokenParser.GetUserId();
	}

	if (SlateName.IsEmpty())
	{
		SlateName = MoveTemp(FileName);
	}

	if (TakeNumber == INDEX_NONE)
	{
		TakeNumber = 1;
	}

	if (UserId.IsEmpty())
	{
		UserId = TEXT("video");
	}

	TakeMetadata.Version.Major = 4;
	TakeMetadata.Version.Minor = 1;

	TakeMetadata.Slate = MoveTemp(SlateName);
	TakeMetadata.TakeNumber = TakeNumber;

	// Create new guid for old takes
	TakeMetadata.UniqueId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	TakeMetadata.DateTime = FileData.CreationTime;
	TakeMetadata.Device.Model = TEXT("MonoVideo");
	
	FTakeMetadata::FVideo Video;
	TValueOrError<TUniquePtr<IVideoReader>, FText> VideoReaderResult = MediaManager.CreateVideoReader(InCurrentTakeFile);
	if (VideoReaderResult.HasValue())
	{
		Video.FrameRate = static_cast<float>(VideoReaderResult.StealValue()->GetFrameRate().AsDecimal());
	}
	else
	{
		UE_LOG(LogMonoVideoLiveLinkDevice, Warning, TEXT("Failed to determine the frame rate for the video file %s"), *InCurrentTakeFile);
	}

	Video.UserId = MoveTemp(UserId);
	Video.Format = FPaths::GetExtension(InCurrentTakeFile);
	Video.Path = InCurrentTakeFile;
	Video.PathType = FTakeMetadata::FVideo::EPathType::File;

	TakeMetadata.Video.Add(MoveTemp(Video));

	// Check if the video file contains audio stream by creating a audio reader from the file
	// If creation fails, we assume that there is no audio in the file
	TValueOrError<TUniquePtr<IAudioReader>, FText> AudioReaderResult = MediaManager.CreateAudioReader(InCurrentTakeFile);
	
	if (AudioReaderResult.HasValue())
	{
		FTakeMetadata::FAudio Audio;
		Audio.UserId = TEXT("audio");
		Audio.Path = InCurrentTakeFile;
		Audio.Duration = static_cast<float>(AudioReaderResult.StealValue()->GetDuration().GetTotalSeconds());

		TakeMetadata.Audio.Add(MoveTemp(Audio));
	}

	return TakeMetadata;
}
