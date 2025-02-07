// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericLiveLinkArchiveDevice.h"

#include "HAL/FileManager.h"
#include "Settings/CaptureManagerSettings.h"

#include "Utils/GenericLiveLinkDeviceLog.h"

#include "LiveLinkFaceMetadata.h"
#include "StereoCameraMetadataParseUtils.h"

#include "Utils/GenericLiveLinkDeviceUtility.h"

DEFINE_LOG_CATEGORY(LogGenericLiveLinkArchiveDevice);

const UGenericLiveLinkArchiveDeviceSettings* UGenericLiveLinkArchiveDevice::GetSettings() const
{
	return CastChecked<UGenericLiveLinkArchiveDeviceSettings>(Settings);
}

TSubclassOf<ULiveLinkDeviceSettings> UGenericLiveLinkArchiveDevice::StaticGetSettingsClass() const
{
	return UGenericLiveLinkArchiveDeviceSettings::StaticClass();
}

FText UGenericLiveLinkArchiveDevice::GetDisplayName() const
{
	return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth UGenericLiveLinkArchiveDevice::GetDeviceHealth() const
{
	return EDeviceHealth::Nominal;
}

FText UGenericLiveLinkArchiveDevice::GetHealthText() const
{
	return FText::FromString("Nominal");
}

void UGenericLiveLinkArchiveDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);

	if (GET_MEMBER_NAME_CHECKED(UGenericLiveLinkArchiveDeviceSettings, StoragePath) == InPropertyChangedEvent.GetMemberPropertyName())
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

FString UGenericLiveLinkArchiveDevice::GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const
{
	FString StoragePath = GetSettings()->StoragePath.Path;

	if (const FString* RelativeTakePath = RelativeTakePaths.Find(InTakeId))
	{
		return FPaths::Combine(StoragePath, *RelativeTakePath);
	}

	return FString();
}

void UGenericLiveLinkArchiveDevice::RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions)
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

void UGenericLiveLinkArchiveDevice::UpdateTakeList_Implementation()
{
	AsyncTask(ENamedThreads::AnyThread, [this]()
	{
		RemoveAllTakes();

		FString StoragePath = GetSettings()->StoragePath.Path;

		TArray<FString> TakeMetadataFiles;
		const bool bIterationResult = IFileManager::Get().IterateDirectoryRecursively(*StoragePath, [&](const TCHAR* InFileNameOrDirectory, bool bInIsDirectory)
		{
			if (!bInIsDirectory)
			{
				const FString CurrentFileName = FPaths::GetCleanFilename(InFileNameOrDirectory);
				if (CurrentFileName == TEXT("take.json"))
				{
					TakeMetadataFiles.Add(InFileNameOrDirectory);
				}
				else if (FPaths::GetExtension(CurrentFileName) == FTakeMetadata::FileExtension)
				{
					TakeMetadataFiles.Add(InFileNameOrDirectory);
				}
			}

			return true;
		});

		for (const FString& CurrentTakeFile : TakeMetadataFiles)
		{
			TOptional<FTakeMetadata> TakeInfoResult = ReadTake(CurrentTakeFile);

			if (TakeInfoResult.IsSet())
			{
				int32 TakeId = AddTake(TakeInfoResult.GetValue());
				FString CurrentDirectory = FPaths::GetPath(CurrentTakeFile);

				FString TakePath = CurrentDirectory.Right(CurrentDirectory.Len() - StoragePath.Len());
				FPaths::NormalizeDirectoryName(TakePath); // Removes trailing slash
				RelativeTakePaths.Add(TakeId, MoveTemp(TakePath));
			}
		}

		ExecuteUpdateTakeListCallback(Execute_GetTakeIdentifiers(this));
	});
}

ELiveLinkDeviceConnectionStatus UGenericLiveLinkArchiveDevice::GetConnectionStatus_Implementation() const
{
	const UGenericLiveLinkArchiveDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		return ELiveLinkDeviceConnectionStatus::Connected;
	}

	return ELiveLinkDeviceConnectionStatus::Disconnected;
}

FString UGenericLiveLinkArchiveDevice::GetHardwareId_Implementation() const
{
	return FPlatformMisc::GetDeviceId();
}

bool UGenericLiveLinkArchiveDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}

bool UGenericLiveLinkArchiveDevice::Connect_Implementation()
{
	const UGenericLiveLinkArchiveDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
		return true;
	}
	
	return false;
}

bool UGenericLiveLinkArchiveDevice::Disconnect_Implementation()
{
	SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
	return true;
}

TOptional<FTakeMetadata> UGenericLiveLinkArchiveDevice::ReadTake(const FString& InCurrentTakeFile)
{
	using namespace UE::CaptureManager;

	FTakeMetadataParser TakeMetadataParser;
	TValueOrError<FTakeMetadata, FTakeMetadataParserError> TakeMetadataResult = TakeMetadataParser.Parse(InCurrentTakeFile);
	FString CurrentDirectory = FPaths::GetPath(InCurrentTakeFile);

	if (TakeMetadataResult.HasError())
	{
		FTakeMetadataParserError ParserError = TakeMetadataResult.StealError();
		FString OriginName = UE::CaptureManager::Private::ErrorOriginToString(ParserError.Origin);

		FString Message =
			FString::Format(TEXT("Unable to parse take metadata file - {0} (Error origin: {1}): {2}"),
							{
								InCurrentTakeFile,
								ParserError.Message.ToString(),
								OriginName
							});

		UE_LOG(LogGenericLiveLinkArchiveDevice, Warning, TEXT("%s"), *Message);

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking backwards compatible take metadata formats"), *CurrentDirectory);

		TArray<FText> ValidationFailures;

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking directory (%s) for pre UE 5.6 LiveLink take metadata format"), *CurrentDirectory);
		TOptional<FTakeMetadata> ParseOldMetadataResult = LiveLinkMetadata::ParseOldLiveLinkTakeMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking directory (%s) for pre UE 5.6 StereoCamera take metadata format"), *CurrentDirectory);
		ParseOldMetadataResult = StereoCameraMetadata::ParseOldStereoCameraMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericLiveLinkArchiveDevice, Error, TEXT("Failed to parse take metadata file: %s"), *CurrentDirectory);

		return {};
	}

	FTakeMetadata& TakeMetadata = TakeMetadataResult.GetValue();

	TOptional<FString> ThumbnailPath = TakeMetadata.Thumbnail.GetThumbnailPath();
	if (ThumbnailPath.IsSet())
	{
		if (FPaths::IsRelative(*ThumbnailPath))
		{
			TakeMetadata.Thumbnail = FTakeThumbnailData(FPaths::ConvertRelativePathToFull(CurrentDirectory, *ThumbnailPath));
		}
	}

	if (!TakeMetadata.Video.IsEmpty())
	{
		for (FTakeMetadata::FVideo& Video : TakeMetadata.Video)
		{
			if (FPaths::IsRelative(*Video.Path))
			{
				Video.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Video.Path);
			}
		}
	}

	if (!TakeMetadata.Depth.IsEmpty())
	{
		for (FTakeMetadata::FVideo& Depth : TakeMetadata.Depth)
		{
			if (FPaths::IsRelative(*Depth.Path))
			{
				Depth.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Depth.Path);
			}
		}
	}

	if (!TakeMetadata.Audio.IsEmpty())
	{
		for (FTakeMetadata::FAudio& Audio : TakeMetadata.Audio)
		{
			if (FPaths::IsRelative(*Audio.Path))
			{
				Audio.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Audio.Path);
			}
		}
	}

	if (!TakeMetadata.Calibration.IsEmpty())
	{
		for (FTakeMetadata::FCalibration& Calib : TakeMetadata.Calibration)
		{
			if (FPaths::IsRelative(*Calib.Path))
			{
				Calib.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Calib.Path);
			}
		}
	}

	return TakeMetadataResult.StealValue();
}