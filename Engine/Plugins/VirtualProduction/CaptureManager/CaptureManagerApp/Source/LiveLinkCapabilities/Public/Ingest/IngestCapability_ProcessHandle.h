// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Templates/ValueOrError.h"
#include "Async/ManagedDelegate.h"

#include "IngestCapability_Options.h"
#include "IngestCapability_TakeInformation.h"

#include "IngestCapability_ProcessHandle.generated.h"

class LIVELINKCAPABILITIES_API FIngestCapability_Error
{
public:

	enum ECode
	{
		Ok = 0,
		AbortedByUser = 1,
		InternalError,
		InvalidArgument,
		DownloaderError,
		UnrealEndpointNotFound,
		UnrealEndpointConnectionTimedOut,
		UnrealEndpointUploadError,
		ConversionError
	};

	FIngestCapability_Error(ECode InCode, FString InMessage);

	ECode GetCode() const;
	const FString& GetMessage() const;

private:

	ECode Code;
	FString Message;
};

UDELEGATE()
DECLARE_DYNAMIC_DELEGATE_TwoParams(FProcessFinishReporter, int32, TakeIdentifier, UIngestCapability_ProcessResult*, IngestProcessResult);
DECLARE_DYNAMIC_DELEGATE_TwoParams(FProcessProgressReporter, int32, TakeIdentifier, double, Progress);

using FIngestProcessProgressReporter = UE::CaptureManager::TManagedDelegate<int32, double>;
using FIngestProcessFinishReporter = UE::CaptureManager::TManagedDelegate<int32, TValueOrError<void, FIngestCapability_Error>>;

UCLASS(BlueprintType)
class LIVELINKCAPABILITIES_API UIngestCapability_ProcessResult : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Live Link Device|Ingest")
	FText Message;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Live Link Device|Ingest")
	int32 Code = 0;

	UFUNCTION(BlueprintCallable, Category = "Live Link Device|Ingest")
	bool IsValid() const;

	UFUNCTION(BlueprintCallable, Category = "Live Link Device|Ingest")
	bool IsError() const;

	static UIngestCapability_ProcessResult* Success();
	static UIngestCapability_ProcessResult* Error(FText InMessage, int32 InCode = -1);
};

UCLASS(BlueprintType)
class LIVELINKCAPABILITIES_API UIngestCapability_ProcessHandle : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Live Link Device|Ingest")
	int32 TakeId = INDEX_NONE;

	UFUNCTION(BlueprintCallable, Category = "Live Link Device|Ingest")
	void Run(const UIngestCapability_Options* InIngestOptions);

	UFUNCTION(BlueprintCallable, Category = "Live Link Device|Ingest")
	void Cancel();

	UPROPERTY(EditAnywhere, Category = "Live Link Device|Ingest")
	FProcessFinishReporter ProcessFinishedReporterDynamic;

	FIngestProcessFinishReporter ProcessFinishedReporter;

	UPROPERTY(EditAnywhere, Category = "Live Link Device|Ingest")
	FProcessProgressReporter ProcessProgressReporterDynamic;

	FIngestProcessProgressReporter ProcessProgressReporter;

private:

	UIngestCapability_ProcessHandle();

	void Initialize(int32 InTakeId, class ILiveLinkDeviceCapability_Ingest* InOwner);

	class ILiveLinkDeviceCapability_Ingest* Owner;

	friend class ILiveLinkDeviceCapability_Ingest;
};