// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDeviceCapability.h"

#include "Templates/ValueOrError.h"
#include "CaptureManagerTakeMetadata.h"

#include "Ingest/IngestCapability_Options.h"
#include "Ingest/IngestCapability_ProcessHandle.h"
#include "Ingest/IngestCapability_UpdateTakeList.h"
#include "Ingest/IngestCapability_TakeInformation.h"
#include "Ingest/IngestCapability_Events.h"

#include "LiveLinkDeviceCapability_Ingest.generated.h"

UINTERFACE(Blueprintable)
class LIVELINKCAPABILITIES_API ULiveLinkDeviceCapability_Ingest : 
	public ULiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	const FName Column_IngestSupport;

	ULiveLinkDeviceCapability_Ingest()
		: Column_IngestSupport(RegisterTableColumn("IngestSupport"))
	{
	}

	virtual SHeaderRow::FColumn::FArguments& GenerateHeaderForColumn(const FName InColumnId, SHeaderRow::FColumn::FArguments& InArgs) override;
	virtual TSharedPtr<SWidget> GenerateWidgetForColumn(const FName InColumnId, const FLiveLinkDeviceWidgetArguments& InArgs, ULiveLinkDevice* InDevice) override;
};

class LIVELINKCAPABILITIES_API ILiveLinkDeviceCapability_Ingest 
	: public ILiveLinkDeviceCapability
#if CPP
	, public UE::CaptureManager::FCaptureEventSource
#endif
{
	GENERATED_BODY()

public:

	ILiveLinkDeviceCapability_Ingest();

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Live Link Device|Ingest")
	UIngestCapability_ProcessHandle* PrepareIngestProcess(int32 InTakeId);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Live Link Device|Ingest")
	void UpdateTakeList();

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Live Link Device|Ingest")
	UIngestCapability_TakeInformation* GetTakeInformation(int32 InTakeId) const;

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Live Link Device|Ingest")
	TArray<int32> GetTakeIdentifiers() const;

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Live Link Device|Ingest")
	UIngestCapability_UpdateTakeListCallback* CreateUpdateTakeListCallback();

	UIngestCapability_ProcessHandle* PrepareIngestProcess_Implementation(int32 InTakeId);
	virtual void UpdateTakeList_Implementation() PURE_VIRTUAL(ILiveLinkDeviceCapability_Ingest::UpdateTakeList_Implementation);
	UIngestCapability_TakeInformation* GetTakeInformation_Implementation(int32 InTakeId) const;
	TArray<int32> GetTakeIdentifiers_Implementation() const;
	UIngestCapability_UpdateTakeListCallback* CreateUpdateTakeListCallback_Implementation();

	TOptional<FTakeMetadata> GetTakeMetadata(int32 InTakeId) const;

protected:

	void ExecuteProcessFinishedReporter(int32 InTakeIdentifier, TValueOrError<void, FIngestCapability_Error> InMaybeError);
	void ExecuteProcessProgressReporter(int32 InTakeIdentifier, double InProgress);
	void ExecuteUpdateTakeListCallback(const TArray<int32>& InTakeIdentifiers);
	
	int32 AddTake(FTakeMetadata InTakeMetadata);
	void RemoveTake(int32 InTakeId);
	void RemoveAllTakes();
	bool UpdateTake(int32 InTakeId, FTakeMetadata InTakeMetadata);

private:

	static TStrongObjectPtr<UIngestCapability_ProcessHandle>
		CreateIngestProcessHandle(int32 InTakeId, ILiveLinkDeviceCapability_Ingest* InOwner);

	virtual void CancelIngest(int32 InTakeId) = 0;
	virtual void RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions) = 0;

	mutable FCriticalSection TakeMetadataMutex;
	TMap<int32, FTakeMetadata> TakeMetadataMap;

	mutable FCriticalSection IngestProcessMutex;
	TMap<int32, TStrongObjectPtr<UIngestCapability_ProcessHandle>> IngestProcessHandles;

	TStrongObjectPtr<UIngestCapability_UpdateTakeListCallback> UpdateTakeListCallback;

	std::atomic_int32_t CurrentTakeId = 0;

	friend class UIngestCapability_ProcessHandle;
};