// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSource.h"

#include "Capabilities/IngestCapability.h"

#include "Async/StopToken.h"
#include "Async/TaskProgress.h"

#include "CaptureManagerTakeMetadata.h"

#include "LiveLinkHubExportManager.h"

#include "CaptureDataConverter.h"

#include "CaptureCommunicationManager.h"

class FGenericArchiveCaptureSource final : public UE::CaptureManager::FCaptureSource
{
public:

	FGenericArchiveCaptureSource(const FString& InName,
								 FString StoragePath);

	~FGenericArchiveCaptureSource();

	virtual FCaptureVoidResult Start() override;
	virtual FCaptureVoidResult Stop() override;

private:

	void ImportTakeHandler(TSharedPtr<FCommandBase> InCommand);
	void UpdateTakeListHandler(TSharedPtr<FCommandBase> InCommand);
	void CancelImportHandler(TSharedPtr<FCommandBase> InCommand);

	FCaptureDataConverterResult<void> RunConversion(UE::CaptureManager::FTakeId InTakeId,
													const UE::CaptureManager::FIngestOptions& InIngestOptions,
													TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
													FCaptureDataConverterParams& InParams);

	void UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress);
	void UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode);

	TOptional<FTakeMetadata> ReadTake(const FString& InCurrentTakeFile);

	FString StoragePath;

	TMap<FString, TUniquePtr<UE::CaptureManager::FCaptureSourceCapability>> OwnedCapabilities;

	struct FContext
	{
		FString TakeName;
		TSharedPtr<UE::CaptureManager::FImportTakeCmd> ImportCmd;
		TSharedPtr<UE::CaptureManager::FTaskProgress> TaskProgress;
		UE::CaptureManager::FTaskProgress::FTask Task;
	};

	TSharedRef<FCommunicationManager> CommunicationManager;
	TWeakPtr<FUploader> Uploader;

	TMap<FGuid, FContext> ImportContexts;
	TMap<UE::CaptureManager::FTakeId, FString> RelativeTakePaths;

	FCriticalSection Mutex;
	TMap<UE::CaptureManager::FTakeId, int32> WorkerForTake;

	TMap<UE::CaptureManager::FTakeId, TUniquePtr<FCaptureDataConverter>> Converters;
	FTakeMetadataParser TakeMetadataParser;
};