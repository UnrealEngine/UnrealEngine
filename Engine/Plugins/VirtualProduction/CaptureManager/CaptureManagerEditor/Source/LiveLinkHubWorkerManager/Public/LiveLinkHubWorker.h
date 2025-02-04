// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Messenger.h"
#include "Features/ConnectAcceptor.h"
#include "Features/UploadStateSender.h"

#include "MessageEndpoint.h"

#include "LiveLinkHubCaptureMessages.h"

#include "LiveLinkHubExportServer.h"
#include "UploadDataMessage.h"

#include "Async/StopToken.h"

#include "Async/TaskProgress.h"

struct FCaptureDataTakeInfo;

namespace UE::CaptureManager
{
struct FCaptureDataAssetInfo;

namespace Private
{

class FLiveLinkHubImportWorker
{
public:
	using FEditorMessenger = FMessenger<FConnectAcceptor, FUploadStateSender>;

	FLiveLinkHubImportWorker(TWeakPtr<FEditorMessenger> InEditorMessenger);
	~FLiveLinkHubImportWorker();

private:

	struct FTakeFileContext
	{
		uint64 TotalLength = 0;
		uint64 RemainingLength = 0;
		float Progress = 0.f;
	};


	void UpdatePaths();
	bool HandleTakeDownload(FUploadDataHeader InHeader, TSharedPtr<UE::CaptureManager::FTcpClientHandler> InClient);
	FUploadVoidResult HandleFileDownload(const FString& InTakeStoragePath,
		const FUploadFileDataHeader& InFileHeader,
		FTakeFileContext& InContext,
		TSharedPtr<UE::CaptureManager::FTcpClientHandler> InClient,
		UE::CaptureManager::FTaskProgress::FTask& InTask);
	void DeleteDownloadedData(const FString& InTakeStoragePath);

	FString MakeTakeStoragePath(const FUploadDataHeader& InHeader);
	FTakeFileContext& AddOrIgnoreContext(const FGuid& InUploadId, uint64 InTotalLength);
	void RemoveContext(const FGuid& InUploadId);

	void SpawnIngestTask(TSharedPtr<FEditorMessenger> InMessenger,
		const FGuid& InCaptureSourceId,
		const FGuid& InTakeUploadId,
		const FString& InTakeStoragePath,
		const FString& InTakeName,
		TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress);

	bool CreateCaptureAsset(const FString& InAssetPath,
		const UE::CaptureManager::FCaptureDataAssetInfo& InResult,
		const FCaptureDataTakeInfo& InTakeInfo);

	void SaveCaptureCreatedAssets(const FString& InAssetPath);

	FCriticalSection ExportMutex;
	TMap<FGuid, FTakeFileContext> TakeFilesContext;

	TSharedRef<FLiveLinkHubExportServer> ExportServer;
	TWeakPtr<FEditorMessenger> Messenger;

	FString DataStorage;
	FString IngestStorage;
};

}
}