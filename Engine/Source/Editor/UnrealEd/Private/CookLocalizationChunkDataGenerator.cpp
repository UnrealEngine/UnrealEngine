// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookLocalizationChunkDataGenerator.h"

#include "IPlatformFileSandboxWrapper.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"

FCookLocalizationChunkDataGenerator::FCookLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FString> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook)
	: ChunkDataGenerator(InCatchAllChunkId, MoveTemp(InLocalizationTargetsToChunk), MoveTemp(InAllCulturesToCook))
{
}

void FCookLocalizationChunkDataGenerator::GenerateChunkDataFiles(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const ITargetPlatform* TargetPlatform, FSandboxPlatformFile* InSandboxFile, TArray<FString>& OutChunkFilenames)
{
	const FString InPlatformName = TargetPlatform->PlatformName();
	const FString LocalizationContentRoot = (InSandboxFile->GetSandboxDirectory() / InSandboxFile->GetGameSandboxDirectoryName() / TEXT("Content") / TEXT("Localization")).Replace(TEXT("[Platform]"), *InPlatformName);
	const FString LocalizationMetadataRoot = (InSandboxFile->GetSandboxDirectory() / InSandboxFile->GetGameSandboxDirectoryName() / TEXT("Metadata") / TEXT("Localization")).Replace(TEXT("[Platform]"), *InPlatformName);
	ChunkDataGenerator.GenerateChunkData(InChunkId, InPackagesInChunk, LocalizationContentRoot, LocalizationMetadataRoot, OutChunkFilenames);
}
