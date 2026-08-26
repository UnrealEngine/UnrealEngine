// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace ASDCore
{
	
struct FLocalAdapterInfo;
struct FApplicationDesc;

struct FASDDownloadResult
{
	bool bDownloaded = false;
	FString InstalledPath;
	FString SelectedAdapterFamily;
	uint64 SelectedABI = 0;
	FString Error;
};

ASDCORE_API bool DownloadPSDBForLocalAdapter(
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory,
	FASDDownloadResult& OutResult);

}
