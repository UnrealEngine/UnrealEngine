// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/IChunkDataGenerator.h"
#include "LocalizationChunkDataGenerator.h"
#include "Misc/Optional.h"

class FName;
class FSandboxPlatformFile;
class ITargetPlatform;

/**
 * Cook-time IChunkDataGenerator adapter. Takes the staging localization root from the cook sandbox and forwards to the host-agnostic FLocalizationChunkDataGenerator in the Localization module.
 */
class FCookLocalizationChunkDataGenerator : public IChunkDataGenerator
{
public:
	FCookLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FString> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook);
	virtual ~FCookLocalizationChunkDataGenerator() override;

	//~ IChunkDataGenerator
	virtual void BeginGenerateChunkDataFiles(FBeginGenerateContext& Context) override;
	virtual void GenerateChunkDataFiles(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const ITargetPlatform* TargetPlatform, FSandboxPlatformFile* InSandboxFile, TArray<FString>& OutChunkFilenames) override;

private:
	int32 CatchAllChunkId;
	/** Number of chunks left to be generated. Counting it down from the initial amount provided by BeginGenerateChunkDataFiles is the only way to infer when the last chunk was generated. */
	int32 ChunksToProcess = 0;
	TArray<FString> LocalizationTargetNames;
	TArray<FString> AllCulturesToCook;

	/** Constructed in BeginGenerateChunkDataFiles, as the staging roots depend on its target platform */
	TOptional<FLocalizationChunkDataGenerator> ChunkDataGenerator;
};
