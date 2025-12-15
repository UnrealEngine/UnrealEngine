// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxFileUtils.h"

#include "JsonObjectConverter.h"
#include "LogFileSandbox.h"
#include "Data/ManifestData.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"

namespace UE::FileSandboxCore
{
bool SaveManifest(const FFileSandboxCore_ManifestData& InData, const FString& InRootDirectory)
{
	FString JSONPayload;
	FJsonObjectConverter::UStructToJsonObjectString(InData, JSONPayload, 0, 0);
	const FString AbsFileName = InRootDirectory / GetManifestFileName();
	const bool bSuccess = FFileHelper::SaveStringToFile(JSONPayload, *AbsFileName);
	UE_CLOG(!bSuccess, LogFileSandbox, Error, TEXT("Failed to write sandbox manifest file %s"), *InRootDirectory);
	return bSuccess;
}

TOptional<FFileSandboxCore_ManifestData> LoadManifest(const FString& InRootDirectory, bool bLogErrorIfNotExist)
{
	FFileSandboxCore_ManifestData ManifestPlatformFileState;
	FString JSONPayload;
	
	const FString AbsFileName = InRootDirectory / GetManifestFileName();
	if (FFileHelper::LoadFileToString(JSONPayload, *AbsFileName))
	{
		const bool bSuccess = FJsonObjectConverter::JsonObjectStringToUStruct(JSONPayload, &ManifestPlatformFileState, 0, 0);
		UE_CLOG(!bSuccess, LogFileSandbox, Error, TEXT("Failed to parse sandbox manifest file %s"), *InRootDirectory);
		return bSuccess ? ManifestPlatformFileState : TOptional<FFileSandboxCore_ManifestData>{};
	}
	
	UE_CLOG(bLogErrorIfNotExist, LogFileSandbox, Error, TEXT("Failed to load sandbox manifest file %s"), *InRootDirectory);
	return {};
}

FString GetManifestFileName()
{
	return TEXT("manifest.json");
}

FString GetMetadataFileName()
{
	return TEXT("metadata.json");
}

FString GetSandboxMountPointRoot(const FString& InSandboxRootPath)
{
	return InSandboxRootPath / TEXT("Sandbox");
}
}
