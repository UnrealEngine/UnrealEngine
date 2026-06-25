// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/IChunkDataGenerator.h"
#include "LocalizationChunkDataGenerator.h"

class FName;
class FSandboxPlatformFile;
class ITargetPlatform;

/**
 * Cook-time IChunkDataGenerator adapter. Derives the staging localization roots from the cook sandbox and forwards to the host-agnostic FLocalizationChunkDataGenerator in the Localization module.
 */
class FCookLocalizationChunkDataGenerator : public IChunkDataGenerator
{
public:
	FCookLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FString> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook);
	virtual ~FCookLocalizationChunkDataGenerator() = default;

	//~ IChunkDataGenerator
	virtual void GenerateChunkDataFiles(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const ITargetPlatform* TargetPlatform, FSandboxPlatformFile* InSandboxFile, TArray<FString>& OutChunkFilenames) override;

private:
	FLocalizationChunkDataGenerator ChunkDataGenerator;
};
