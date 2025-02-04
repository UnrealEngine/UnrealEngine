// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapabilityProperty.h"
#include "LiveLinkHubScriptStatus.h"

#include "ULiveLinkHubCaptureDevice.generated.h"

USTRUCT(BlueprintType)
struct FLiveLinkHubTakeMetadata
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Metadata)
	FString SlateName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Metadata)
	int32 TakeNumber = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Metadata)
	FString DateTime;

	UPROPERTY()
	int32 TakeId = 0;

	UPROPERTY()
	/** Identifies which start/stop session this information belongs to, to ensure the TakeId is still valid */
	FGuid SessionId;
};

USTRUCT(BlueprintType)
struct FLiveLinkHubFetchTakesResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Result)
	FLiveLinkHubScriptStatus Status;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Result)
	TArray<FLiveLinkHubTakeMetadata> Takes;
};

USTRUCT(BlueprintType)
struct FLiveLinkHubConversionSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General)
	FString WorkingDirectory;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Audio)
	FString AudioFormat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Audio)
	FString AudioFileNamePrefix;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Video)
	FString VideoFormat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Video)
	FString VideoFileNamePrefix;

	// TODO: Make enum visible to python, or map python enum to c++ enum
	// UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Video)
	// int32 PixelFormat = 0;
};

UCLASS(Abstract)
class ULiveLinkHubCaptureDevice : public UObject
{
	GENERATED_BODY()

public:
	ULiveLinkHubCaptureDevice();
	~ULiveLinkHubCaptureDevice();

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubScriptStatus Start(int32 InTimeoutSeconds);

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubScriptStatus Stop();

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubScriptStatus ImportTake(const FLiveLinkHubTakeMetadata& InTake, const FLiveLinkHubConversionSettings& InConversionSettings) const;

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubFetchTakesResult FetchTakes() const;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Info)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Info)
	FString FactoryId;

private:
	struct FImpl;
	TPimplPtr<FImpl> ImplPtr;

	virtual TMap<FString, FPropertyValue> GetCreationParameters() PURE_VIRTUAL(ULiveLinkHubCaptureDevice::GetCreationParameters, return {}; );
};

