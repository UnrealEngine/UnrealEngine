// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"

void TestOnDemandTocLoading(const FString& DirectoryPath)
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== Testing OnDemand TOC Loading ==="));
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Directory Path: %s"), *DirectoryPath);

	// Verify directory exists
	if (!FPaths::DirectoryExists(DirectoryPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Directory does not exist: %s"), *DirectoryPath);
		return;
	}

	// Search for .utoc files
	TArray<FString> UtocFiles;
	IFileManager::Get().FindFiles(UtocFiles, *FPaths::Combine(DirectoryPath, TEXT("*.utoc")), true, false);

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .utoc files"), UtocFiles.Num());

	for (const FString& UtocFile : UtocFiles)
	{
		FString FullPath = FPaths::Combine(DirectoryPath, UtocFile);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  %s"), *UtocFile);
	}

	// Search for .uondemandtoc files
	TArray<FString> OnDemandTocFiles;
	IFileManager::Get().FindFiles(OnDemandTocFiles, *FPaths::Combine(DirectoryPath, TEXT("*.uondemandtoc")), true, false);

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .uondemandtoc files"), OnDemandTocFiles.Num());

	for (const FString& OnDemandTocFile : OnDemandTocFiles)
	{
		FString FullPath = FPaths::Combine(DirectoryPath, OnDemandTocFile);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  %s"), *OnDemandTocFile);
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("=== OnDemand TOC Loading Test Complete ==="));
}
