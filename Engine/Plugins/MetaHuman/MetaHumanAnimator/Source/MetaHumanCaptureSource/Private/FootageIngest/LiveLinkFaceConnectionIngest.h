// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFaceFootageIngest.h"

#include "Control/ControlMessenger.h"
#include "Utils/LiveLinkFaceConnectionExportStreams.h"

class FLiveLinkFaceConnectionIngest final
    : public FLiveLinkFaceIngestBase
{
public:

    FLiveLinkFaceConnectionIngest(const FString& InDeviceIPAddress,
                                  uint16 InDeviceControlPort,
								  bool bInShouldCompressDepthFiles);

	virtual ~FLiveLinkFaceConnectionIngest() override;
    //~ IFootageRetrievalAPI interface
    virtual void Startup(ETakeIngestMode InMode) override;
    virtual void Shutdown() override;
	virtual void GetTakes(const TArray<TakeId>& InIdList, TPerTakeCallback<void> InCallback) override;
	virtual void RefreshTakeListAsync(TCallback<void> InCallback) override;

    //~ FLiveLinkFaceIngestBase interface
    const FString& GetTakesOriginDirectory() const override;

    virtual bool IsProcessing() const override;
	virtual void CancelProcessing(const TArray<TakeId>& InIdList) override;

private:
	struct FCommsRequestParams {
		bool bForceFetchingTakeList = false;
		TCallback<void> ClientCallback = TCallback<void>{};
	};

	static constexpr int32 ConnectInterval = 5; // Seconds

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	using FFilesMap = TMap<FString, TArray<FGetTakeMetadataResponse::FFileObject>>;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	using FExportMap = TMap<uint32, FString>; // Take name

	void OnProgressReport(const FString& InTakeName, float InProgress);
	void OnExportFinished(const FString& InTakeName, TProtocolResult<void> InResult);

	void OnControlClientDisconnected(const FString& InCause);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    FLiveLinkFaceTakeMetadata CreateTakeMetadata(const FGetTakeMetadataResponse::FTakeObject& InTake);
    FLiveLinkFaceVideoMetadata CreateVideoMetadata(const FGetTakeMetadataResponse::FVideoObject& InVideo);
    FLiveLinkFaceAudioMetadata CreateAudioMetadata(const FGetTakeMetadataResponse::FAudioObject& InAudio);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void CancelAllExports();
	void CancelCleanup(const FString& InTakeName);

	void StartConnectTimer(bool bInInvokeDelay = false);
	void StopConnectTimer();
	void StartConnectTimer_GameThread(float InInvokeDelay);
	void StopConnectTimer_GameThread();
	void OnConnectTimer();

	void ConnectControlClient(FCommsRequestParams InParams);
	bool CheckIfTakeExists(const FString& InTakeName) const;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TArray<TakeId> AddTakes(const TArray<FGetTakeMetadataResponse::FTakeObject>& InTakeObjects);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TProtocolResult<TakeId> FindTakeIdByName(const FString& InTakeName) const;
	void RemoveExportByName(const FString& InTakeName);

	void FetchThumbnails(TArray<TakeId> InIdList);
	TArray<FString> GetTakeNamesByIds(TArray<TakeId> InTakeIds);

	void InvokeGetTakesCallbackFromGameThread();

	bool StartCaptureHandler(TSharedPtr<FBaseCommandArgs> InCommand);
	bool StopCaptureHandler(TSharedPtr<FBaseCommandArgs> InCommand);

	void ClearCachedTakesWithEvent();

	void RegisterForAllEvents();
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	void OnEvent(TSharedPtr<FControlUpdate> InEvent);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void AddTakeByName(const FString& InTakeName);
	void RemoveTakeByName(const FString& InTakeName);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    static bool TakeContainsFiles(const FGetTakeMetadataResponse::FTakeObject& Take, const TArray<FString>& FileNames);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    FString DeviceIPAddress;
    uint16 DeviceControlPort;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    FControlMessenger ControlMessenger;

	TUniquePtr<FExportClient> ExportClient;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    mutable FCriticalSection ExportMapMutex;
	FExportMap ExportMap;

    TArray<TakeId> CurrentTakeIdList;

	FFilesMap FilesTakeContainsMap;

	std::atomic<bool> bIsConnected;
	FTimerHandle ConnectionTimer;
	TQueueRunner<FCommsRequestParams> CommsThread;

	TPerTakeCallback<void> GetTakesCallback;
};
