// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 * Produce the per-chunk LocRes/LocMeta for every container in FilesPerContainer. The output goes under OutputDir, in
	 * the layout of the cook output, for example "<OutputDir>/<ProjectName>/Content/Localization/...". The debug
	 * manifests and archives go under "<MetadataDir>/Localization". They hold all text as plain text, so staging must
	 * not stage MetadataDir. The loc-chunking rules (targets to chunk, catch-all chunk, cultures) are read from
	 * UProjectPackagingSettings + the Staging blocklist, exactly as the cook does. Plugin targets are chunked only when
	 * bChunkPluginLocalizationTargets is true. ContainerToChunk gives the chunk of a container from the chunk
	 * assignment. A container that is not in ContainerToChunk gets its chunk from its name, through NamedChunkNameToId.
	 */
	LOCALIZATION_API int32 GenerateLocalizationByChunk(const FString& OutputDir, const FString& MetadataDir, const FString& ProjectName, const TMap<FString, TArray<FName>>& FilesPerContainer, const TMap<FString, int32>& ContainerToChunk, const TMap<FString, int32>& NamedChunkNameToId, const FConfigFile& GameConfig);
}
