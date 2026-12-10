// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookLocalizationChunkDataGenerator.h"

#include "Algo/Transform.h"
#include "CookOnTheSide/CookLog.h"
#include "IPlatformFileSandboxWrapper.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

FCookLocalizationChunkDataGenerator::FCookLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FString> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook)
	: CatchAllChunkId(InCatchAllChunkId)
	, LocalizationTargetNames(MoveTemp(InLocalizationTargetsToChunk))
	, AllCulturesToCook(MoveTemp(InAllCulturesToCook))
{
}

FCookLocalizationChunkDataGenerator::~FCookLocalizationChunkDataGenerator()
{
	// The countdown never reached zero, so FinalizeGeneratedChunks never ran and no target wrote its primary
	// LocMeta - leaving every chunked target's data unreferenced and unloadable, not just the missing chunks'.
	UE_CLOGF(ChunkDataGenerator.IsSet() && ChunksToProcess != 0, LogCook, Error,
		"%d of the chunk(s) staged by BeginGenerateChunkDataFiles were never generated - no chunked localization data will be loaded at runtime.", ChunksToProcess);
}

void FCookLocalizationChunkDataGenerator::BeginGenerateChunkDataFiles(FBeginGenerateContext& Context)
{
	FSandboxPlatformFile* CookSandboxFile = Context.GetSandboxFile();
	// The staging root path depends on the target platform, which is known at this point
	const FString PlatformName = Context.GetTargetPlatform()->PlatformName();
	const FString LocalizationContentRoot = (CookSandboxFile->GetSandboxDirectory() / CookSandboxFile->GetGameSandboxDirectoryName() / TEXT("Content") / TEXT("Localization")).Replace(TEXT("[Platform]"), *PlatformName);
	const FString LocalizationMetadataRoot = (CookSandboxFile->GetSandboxDirectory() / CookSandboxFile->GetGameSandboxDirectoryName() / TEXT("Metadata") / TEXT("Localization")).Replace(TEXT("[Platform]"), *PlatformName);

	TArray<FChunkedLocalizationTarget> Targets;
	Targets.Reserve(LocalizationTargetNames.Num());
	Algo::Transform(LocalizationTargetNames, Targets, [&LocalizationContentRoot, &LocalizationMetadataRoot](const FString& TargetName)
	{
		return FChunkedLocalizationTarget::MakeProjectTarget(TargetName, LocalizationContentRoot, LocalizationMetadataRoot);
	});

	UE_CLOGF(ChunkDataGenerator.IsSet() && ChunksToProcess != 0, LogCook, Error,
		"Concurrency error: %d of the chunk(s) staged by the previous BeginGenerateChunkDataFiles were not generated - their localization data will be missing.", ChunksToProcess);
	ChunkDataGenerator.Emplace(CatchAllChunkId, MoveTemp(Targets), AllCulturesToCook, Context.GetAllChunks());
	ChunksToProcess = Context.GetCurrentChunkIds().Num();

	// Nothing will call GenerateChunkDataFiles, so the countdown below would never reach the finalize step. Warning
	// rather than Error: a cook that produces no chunks at all is unusual but not proven to be a failure by itself.
	UE_CLOGF(ChunksToProcess == 0, LogCook, Warning, "No chunks were staged for %d localization target(s) - no chunked localization data will be loaded at runtime.", LocalizationTargetNames.Num());
}

void FCookLocalizationChunkDataGenerator::GenerateChunkDataFiles(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const ITargetPlatform*, FSandboxPlatformFile*, TArray<FString>& OutChunkFilenames)
{
	checkf(ChunkDataGenerator.IsSet() && ChunksToProcess > 0, TEXT("BeginGenerateChunkDataFiles must run before GenerateChunkDataFiles is called."));

	ChunkDataGenerator->GenerateChunkData(InChunkId, InPackagesInChunk, OutChunkFilenames);

	// Each primary LocMeta declares the chunks its target was split across, so it can only be written once every
	// chunk has been generated. Its path was already reported in OutChunkFilenames when its own chunk was
	// generated, and the cook reads the file from disk afterwards, so writing it late here is still picked up.
	if (--ChunksToProcess == 0 && !ChunkDataGenerator->FinalizeGeneratedChunks())
	{
		UE_LOGF(LogCook, Error, "Failed to correctly finalize all the chunks that one or more localization targets were split across - chunked localization data won't be loaded at runtime.");
	}
}
