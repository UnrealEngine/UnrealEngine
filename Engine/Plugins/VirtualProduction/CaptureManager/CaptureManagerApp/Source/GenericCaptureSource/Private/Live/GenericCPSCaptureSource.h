// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSource.h"

#include "Capabilities/IngestCapability.h"

#include "CPS/CPSDevice.h"

#include "Async/StopToken.h"
#include "Async/TaskProgress.h"

#include "CaptureManagerTakeMetadata.h"
#include "LiveLinkHubExportManager.h"

#include "CaptureDataConverter.h"

#include "CaptureCommunicationManager.h"

// TODO: Consider having a base class for Generic CPS source and Generic Archive source
// and use that base class
class FGenericCPSCaptureSource final : public UE::CaptureManager::FCaptureSource
{
public:

	FGenericCPSCaptureSource(const FString& InName,
							 FString InIpAddress,
							 uint16 InPort);

	~FGenericCPSCaptureSource();

	virtual FCaptureVoidResult Start() override;
	virtual FCaptureVoidResult Stop() override;

private:

	void RecordingCommandHandler(TSharedPtr<FCommandBase> InCommand);

	void ImportTakeHandler(TSharedPtr<FCommandBase> InCommand);
	void UpdateTakeListHandler(TSharedPtr<FCommandBase> InCommand);
	void CancelImportHandler(TSharedPtr<FCommandBase> InCommand);
	void CancelImport(UE::CaptureManager::FTakeId InTakeId);

	void OnExportProgressReport(float InProgress,
								UE::CaptureManager::FTaskProgress::FTask InTask);
	void OnExportFinished(UE::CaptureManager::TProtocolResult<void> InResult,
						  FString InTakeName,
						  UE::CaptureManager::FTakeId InTakeId,
						  TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
						  TSharedPtr<UE::CaptureManager::FImportTakeCmd> InCmd);

	void ConvertData(const FString& InTakeName, 
					 UE::CaptureManager::FTakeId InTakeId,
					 TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
					 TSharedPtr<UE::CaptureManager::FImportTakeCmd> InCmd);

	FCaptureDataConverterResult<void> RunConversion(UE::CaptureManager::FTakeId InTakeId,
													const UE::CaptureManager::FIngestOptions& InIngestOptions,
													TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
													FCaptureDataConverterParams& InParams);

	void UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress);
	void UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode);

	TOptional<FTakeMetadata> ParseTake(const FString& InTakeName);
	TArray<FString> ExtractFileNames(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake);

	void HandleConnectionChanged(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSStateUpdate(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);
	void HandleCPSEvent(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent);

	FTakeMetadata ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake);

	TSharedPtr<FCPSDevice> Device;

	TMap<FString, TUniquePtr<UE::CaptureManager::FCaptureSourceCapability>> OwnedCapabilities;

	uint64 TotalBytes = 0;
	uint64 RemainingBytes = 0;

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

	FCriticalSection Mutex;
	TMap<UE::CaptureManager::FTakeId, int32> WorkerForTake;

	TMap<UE::CaptureManager::FTakeId, TUniquePtr<FCaptureDataConverter>> Converters;
	FTakeMetadataParser TakeMetadataParser;
};