// Copyright Epic Games, Inc. All Rights Reserved.

#include "BaseIngestLiveLinkDevice.h"

#include "HAL/FileManager.h"
#include "CaptureCommunicationManagerModule.h"
#include "Settings/CaptureManagerSettings.h"

#include "Utils/IngestLiveLinkDeviceUtils.h"
#include "Utils/IngestLiveLinkDeviceLog.h"

#include "CaptureDataConverter.h"

#include "CaptureCommunicationManager.h"

DEFINE_LOG_CATEGORY(LogIngestLiveLinkDevice);

namespace UE::CaptureManager::Private
{

TSharedRef<FCommunicationManager> GetCommunicationManager()
{
	FCaptureCommunicationManagerModule& CaptureCommunicationManagerModule =
		FModuleManager::LoadModuleChecked<FCaptureCommunicationManagerModule>("CaptureCommunicationManager");
	return CaptureCommunicationManagerModule.GetManager();
}

}

class UBaseIngestLiveLinkDevice::FImpl
{
public:

	FImpl(UBaseIngestLiveLinkDevice* InOwner, TSharedPtr<FCommunicationManager> InCommunicationManager);

	void IngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions, TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress);
	void CancelIngest(int32 InTakeId);

private:

	FCaptureDataConverterResult<void> RunConversion(int32 InTakeId,
													TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions,
													TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
													FCaptureDataConverterParams& InParams);

	void UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress);
	void UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode);

	void TryCleanUpWorkingDirectory(const FString& InWorkingDirectory);

	struct FContext
	{
		FString TakeName;
		int32 TakeId = INDEX_NONE;
		TStrongObjectPtr<const UIngestCapability_Options> IngestOptions;
		TSharedPtr<UE::CaptureManager::FTaskProgress> TaskProgress;
		UE::CaptureManager::FTaskProgress::FTask Task;
	};

	UBaseIngestLiveLinkDevice* Owner;

	TSharedPtr<FCommunicationManager> CommunicationManager;
	TWeakPtr<FUploader> Uploader;

	TMap<FGuid, FContext> ImportContexts;

	FCriticalSection Mutex;
	TMap<int32, int32> WorkerForTake;

	TMap<int32, TUniquePtr<FCaptureDataConverter>> Converters;
};

UBaseIngestLiveLinkDevice::FImpl::FImpl(UBaseIngestLiveLinkDevice* InOwner, TSharedPtr<FCommunicationManager> InCommunicationManager)
	: Owner(InOwner)
	, CommunicationManager(MoveTemp(InCommunicationManager))
{
}

void UBaseIngestLiveLinkDevice::FImpl::IngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions, TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress)
{
	TStrongObjectPtr<const UIngestCapability_Options> IngestOptions(InIngestOptions);

	using namespace UE::CaptureManager;

	FString TakeFullPath = Owner->GetFullTakePath(InTakeId);

	if (TakeFullPath.IsEmpty())
	{
		check(false);
		FString Message = FString::Printf(TEXT("Failed to lookup take directory for take id %d"), InTakeId);
		Owner->ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::InvalidArgument, MoveTemp(Message)));
		return;
	}

	TOptional<FTakeMetadata> MaybeTakeMetadata = Owner->GetTakeMetadata(InTakeId);
	if (!MaybeTakeMetadata.IsSet())
	{
		check(false);
		FString Message = FString::Printf(TEXT("Failed to lookup take metadata for take id %d (TakePath=%s)"), InTakeId, *TakeFullPath);
		Owner->ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::InvalidArgument, MoveTemp(Message)));
		return;
	}

	FTakeMetadata TakeMetadata = MoveTemp(MaybeTakeMetadata.GetValue());

	FString TakeName = TakeMetadata.Slate + TEXT("_") + FString::FromInt(TakeMetadata.TakeNumber);

	const FString TakeConversionDirectory = IngestOptions->WorkingDirectory;

	FGuid TakeUploadId = FGuid::NewGuid();

	FCaptureDataConverterParams Params;
	Params.TakeName = TakeName;
	Params.TakeMetadata = TakeMetadata;
	Params.TakeOriginDirectory = MoveTemp(TakeFullPath);
	Params.TakeOutputDirectory = FPaths::Combine(TakeConversionDirectory, TakeName + TEXT("_") + TakeUploadId.ToString());

	FCaptureDataConverterResult<void> Result = RunConversion(InTakeId, IngestOptions, InTaskProgress, Params);

	Converters.Remove(InTakeId);

	if (Result.HasValue())
	{
		if (!Uploader.IsValid())
		{
			Uploader = CommunicationManager->GetUploader(Owner->DeviceGuid,
														 Owner->GetDisplayName().ToString(),
														 FUploader::FUploadStateUpdate::CreateRaw(this, &FImpl::UploadTakeStateHandler),
														 FUploader::FUploadFinished::CreateRaw(this, &FImpl::UploadTakeFinished));
		}

		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			FScopeLock Lock(&Mutex);

			FTaskProgress::FTask UploadTask = InTaskProgress->StartTask();

			ImportContexts.Add(TakeUploadId, { TakeName, InTakeId, IngestOptions, InTaskProgress, UploadTask });

			int32 Worker = SharedUploader->UploadTake(TakeUploadId, Params.TakeOutputDirectory, MoveTemp(TakeMetadata));
			WorkerForTake.Add(InTakeId, Worker);
		}
		else
		{
			TryCleanUpWorkingDirectory(*Params.TakeOutputDirectory);

			FString Message = TEXT("Failed to upload take: Uploader not found");
			Owner->ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::UploaderNotFound, MoveTemp(Message)));
		}
	}
	else
	{
		TryCleanUpWorkingDirectory(*Params.TakeOutputDirectory);

		FCaptureDataConverterError Error = Result.StealError();

		FText Message = FText::Join(FText::FromString(TEXT("\n\r")), Error.GetErrors());
		Owner->ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::ConversionError, Message.ToString()));
	}
}

void UBaseIngestLiveLinkDevice::FImpl::CancelIngest(int32 InTakeId)
{
	if (TUniquePtr<FCaptureDataConverter>* Converter = Converters.Find(InTakeId))
	{
		(*Converter)->Cancel();
	}

	int32 WorkerId = INDEX_NONE;

	{
		FScopeLock Lock(&Mutex);
		if (int32* WorkerIdElem = WorkerForTake.Find(InTakeId))
		{
			WorkerId = *WorkerIdElem;
		}
	}

	if (WorkerId != INDEX_NONE)
	{
		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			SharedUploader->AbortUpload(WorkerId);
		}
		else
		{
			// If `UploadTakeFinished` is not called (eg. connection between LLH and UE broke), `Uploader` will be deleted, but UI will stay in state where import is in progress 99.9%.
			// Clicking stop button at that moment will not enter if block above, as uploader does not exist, so in that case we have to manually cleanup the workspace and put UI in proper state.
			FScopeLock Lock(&Mutex);

			TMap<FGuid, FContext> FilteredMap = ImportContexts.FilterByPredicate([InTakeId](const TPair<FGuid, FContext>& Item) -> bool
			{
				return Item.Value.TakeId == InTakeId;
			});

			check(FilteredMap.Num() == 1);
			TMap<FGuid, FContext>::TConstIterator FoundContext = FilteredMap.CreateConstIterator();
			check(FoundContext);

			const FContext& Context = FoundContext->Value;

			const FString TakeDirectory = FPaths::Combine(Context.IngestOptions->WorkingDirectory,
														  Context.TakeName + TEXT("_") + FoundContext->Key.ToString());
			TryCleanUpWorkingDirectory(TakeDirectory);

			FString Message = TEXT("Aborted by user");
			Owner->ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::AbortedByUser, MoveTemp(Message)));

			ImportContexts.Remove(FoundContext->Key);

			WorkerForTake.Remove(InTakeId);
		}
	}
}


FCaptureDataConverterResult<void> UBaseIngestLiveLinkDevice::FImpl::RunConversion(int32 InTakeId,
																				  TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions,
																				  TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
																				  FCaptureDataConverterParams& InParams)
{
	using namespace UE::CaptureManager;

	FTaskProgress::FTask ConvertTask = InTaskProgress->StartTask();

	FCaptureConvertVideoOutputParams VideoParams;
	VideoParams.Format = InIngestOptions->Video.Format;
	VideoParams.ImageFileName = InIngestOptions->Video.FileNamePrefix;
	VideoParams.OutputPixelFormat = Private::ConvertPixelFormat(InIngestOptions->Video.PixelFormat);
	VideoParams.Rotation = Private::ConvertImageRotation(InIngestOptions->Video.Rotation);

	InParams.VideoOutputParams = MoveTemp(VideoParams);

	FCaptureConvertAudioOutputParams AudioParams;
	AudioParams.Format = InIngestOptions->Audio.Format;
	AudioParams.AudioFileName = InIngestOptions->Audio.FileNamePrefix;

	InParams.AudioOutputParams = MoveTemp(AudioParams);

	FCaptureConvertDepthOutputParams DepthParams;
	DepthParams.ImageFileName = TEXT("depth");
	DepthParams.Rotation = Private::ConvertImageRotation(InIngestOptions->Video.Rotation); // Apply the same rotation as video to depth stream

	InParams.DepthOutputParams = MoveTemp(DepthParams);

	FCaptureConvertCalibrationOutputParams CalibrationParams;
	CalibrationParams.FileName = TEXT("calibration");

	InParams.CalibrationOutputParams = MoveTemp(CalibrationParams);

	FCaptureDataConverter::FProgressReporter ProgressReporter =
		FCaptureDataConverter::FProgressReporter::CreateLambda([ConvertTask](const double InProgress) mutable
	{
		ConvertTask.Update(InProgress);
	});

	TUniquePtr<FCaptureDataConverter>& Converter = Converters.FindOrAdd(InTakeId, MakeUnique<FCaptureDataConverter>());
	return Converter->Run(InParams, MoveTemp(ProgressReporter));
}

void UBaseIngestLiveLinkDevice::FImpl::UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress)
{
	if (!ensure(InTakeUploadId.IsValid()))
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		Context->Task.Update(InProgress);
	}
}

void UBaseIngestLiveLinkDevice::FImpl::UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode)
{
	using namespace UE::CaptureManager;

	if (!ensure(InTakeUploadId.IsValid()))
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (const FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		const FString ConversionDirectory = FPaths::Combine(Context->IngestOptions->WorkingDirectory,
															Context->TakeName + TEXT("_") + InTakeUploadId.ToString());
		TryCleanUpWorkingDirectory(ConversionDirectory);

		if (InMessage.IsEmpty())
		{
			Owner->ExecuteProcessFinishedReporter(Context->TakeId, MakeValue());
		}
		else
		{
			Owner->ExecuteProcessFinishedReporter(Context->TakeId, MakeError(FIngestCapability_Error::UploaderError, InMessage));
		}

		ImportContexts.Remove(InTakeUploadId);

		WorkerForTake.Remove(Context->TakeId);
	}
}

void UBaseIngestLiveLinkDevice::FImpl::TryCleanUpWorkingDirectory(const FString& InWorkingDirectory)
{
	const UCaptureManagerSettings* CaptureManagerSettings = GetDefault<UCaptureManagerSettings>();
	check(CaptureManagerSettings);

	const bool bShouldCleanWorkingDirectory = CaptureManagerSettings->bShouldCleanWorkingDirectory;
	if (bShouldCleanWorkingDirectory)
	{
		IFileManager::Get().DeleteDirectory(*InWorkingDirectory, false, true);
		UE_LOG(LogIngestLiveLinkDevice, Display, TEXT("Deleting directory: %s"), *InWorkingDirectory);
	}
}


FGuid UBaseIngestLiveLinkDevice::GetDeviceGuid() const
{
	return DeviceGuid;
}

void UBaseIngestLiveLinkDevice::OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings)
{
	DeviceGuid = InDeviceGuid;

	Impl = MakePimpl<FImpl>(this, UE::CaptureManager::Private::GetCommunicationManager());

	Super::OnDeviceAdded(DeviceGuid, InSettings);
}

void UBaseIngestLiveLinkDevice::OnDeviceRemoved()
{
	RemoveAllTakes();

	Super::OnDeviceRemoved();
}

void UBaseIngestLiveLinkDevice::IngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions, TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress)
{
	Impl->IngestTake(InTakeId, InIngestOptions, MoveTemp(InTaskProgress));
}

void UBaseIngestLiveLinkDevice::CancelIngest(int32 InTakeId)
{
	Impl->CancelIngest(InTakeId);
}