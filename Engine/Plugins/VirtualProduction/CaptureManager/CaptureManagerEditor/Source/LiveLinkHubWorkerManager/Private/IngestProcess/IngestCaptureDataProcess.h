// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

#include "Containers/UnrealString.h"

#include "IngestProcessData.h"
#include "IngestCaptureData.h"
#include "Async/StopToken.h"

class FIngestCaptureDataProcess
{
public:
	static TValueOrError<FIngestProcessResult, FText> StartIngestProcess(const FString& InTakeStoragePath,
																		 const FString& InTakeName,
																		 const FGuid& InTakeUploadId,
																		 const FString& InIngestStorage);

private:

	static UE::CaptureManager::FCreateAssetsData PrepareAssetsData(const FString& InTakeIngestDirectory,
																   const FString& InTakeName,
																   const FIngestCaptureData& InIngestCaptureData);

	static void ConvertPathsToFull(const FString& InTakeStoragePath, FIngestCaptureData& OutIngestCaptureData);
};