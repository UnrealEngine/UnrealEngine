// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Experimental/UnifiedError/UnifiedError.h"
#include "UObject/UObjectGlobals.h"


DECLARE_ERROR_MODULE(StreamableManager, 0x10);


DECLARE_ERROR_ONEPARAM(PackageLoadFailed, 1, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadError", "Failed to load package {PackageName}"), FString, PackageName, TEXT("Unknown"));

DECLARE_ERROR(PackageLoadCancelled, 2, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadCancelled", "Async load canceled"));
DECLARE_ERROR(DownloadError, 3, StreamableManager, NSLOCTEXT("StreamableManager", "DownloadError", "Failed to download"));
DECLARE_ERROR_ONEPARAM(PackageNameInvalid, 4, StreamableManager, NSLOCTEXT("StreamableManager", "PackageNameInvalid", "Found invalid package name {InvalidPackageName}"), FString, InvalidPackageName, TEXT("Unknown"));


DECLARE_ERROR_ONEPARAM(MissingDownloadParams, 5, StreamableManager, NSLOCTEXT("StreamableManager", "MissingDownloadParams", "Missing download params for primary asset {PrimaryAssetName}"), FString, PrimaryAssetName, TEXT("Unknown"));
DECLARE_ERROR(IoStoreNotFound, 6, StreamableManager, NSLOCTEXT("StreamableManager", "IoStoreNotFound", "IoStore did not load correctly."));
DECLARE_ERROR_ONEPARAM(SyncLoadIncomplete, 7, StreamableManager, NSLOCTEXT("StreamableManager", "SyncLoadIncomplete", "Sync load did not complete correctly for {DebugName}."), FString, DebugName, TEXT("Unknown"));

DECLARE_ERROR(AsyncLoadFailed, 8, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadFailed", "Async load failed."));
DECLARE_ERROR(AsyncLoadCancelled, 9, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadCancelled", "Async load cancelled."));
DECLARE_ERROR_ONEPARAM(AsyncLoadUnknownError, 10, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadUnknownError", "Unknown async loading error {AsyncLoadingErrorId}."), int32, AsyncLoadingErrorId, -1);


DECLARE_ERROR(UnknownError, 11, StreamableManager, NSLOCTEXT("StreamableManager", "UnknownError", "Unknown error occured while streaming asset"));


namespace UE::UnifiedError::StreamableManager
{
	class FStreamableManagerErrorDetails : public FDynamicErrorDetails
	{
		DECLARE_FERROR_DETAILS(StreamableManager, FStreamableManagerErrorDetails);
	private:
		FString SoftObjectPath;
		FStreamableManagerErrorDetails() = default;
	public:

		FStreamableManagerErrorDetails(const FString& InSoftObjectPath) : SoftObjectPath(InSoftObjectPath)
		{}

		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
		{
			OutProperties.AddProperty(UTF8TEXTVIEW("SoftObjectPath"), SoftObjectPath);
			FDynamicErrorDetails::GetErrorProperties(Error, OutProperties);
		}

		const FString& GetSoftObjectPath() const { return SoftObjectPath; }
	};

	UE::UnifiedError::FError GetStreamableError(EAsyncLoadingResult::Type Result);
}

//DECLARE_DYNAMIC_ERROR_CONTEXT(StreamableManagerContext, )
