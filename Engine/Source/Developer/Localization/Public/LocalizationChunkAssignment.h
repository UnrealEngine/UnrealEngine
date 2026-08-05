// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

class FConfigFile;

/**
 * Shared localization-chunking entry points, extracted from ChunkAssignerCommandlet so the same logic runs
 * from the cooker-side commandlet and from a standalone CLI tool (LocResChunker) without booting the editor.
 */
namespace UE::LocalizationChunking
{
	/**
	 * Resolve a "pakchunk"-prefixed container name to its integer chunk id.
	 * Returns INDEX_NONE for a non-"pakchunk" name, or when the remainder matches no known chunk.
	 */
	LOCALIZATION_API int32 ResolveContainerChunkId(const FString& ContainerName, const TMap<FString, int32>& NamedChunkNameToId);

	/**
	 * Produce the per-chunk LocRes/LocMeta for every container in ChunkPackages, writing into the cook output's
	 * staging localization tree under CookOutputDir. The loc-chunking rules (targets to chunk, catch-all chunk,
	 * cultures) are read from UProjectPackagingSettings + the Staging blocklist, exactly as the cook does. Named
	 * containers are resolved via NamedChunkNameToId.
	 */
	LOCALIZATION_API int32 GenerateLocalizationByChunk(const FString& CookOutputDir, const FString& ProjectName, const TMap<FString, TArray<FName>>& ChunkPackages, const TMap<FString, int32>& NamedChunkNameToId, const FConfigFile& GameConfig);
}
