// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Hash/ShaderHash.h"
#include "IO/IoHash.h"

/** Identity of a contributed or installed resource; RawHash is the hash of the resource as the library stores it (header without pipeline usage, then code). */
struct FShaderLibraryResourceDescriptor
{
	FShaderHash ShaderHash;
	FIoHash RawHash;
	uint32 UncompressedSize = 0;
	uint32 CompressedSize = 0;
	uint8 Frequency = 0;
};

#if WITH_EDITORONLY_DATA
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "UObject/NameTypes.h"

/** Complete metadata and exact selected identities of one effective library or Stage view. */
struct FShaderLibraryMetadataState
{
	FSerializedShaderArchive Metadata;
	TArray<FShaderLibraryResourceDescriptor> SelectedResources;
	// Empty means every row is unknown; otherwise exactly one entry per selected resource, permuted with them.
	TArray<FShaderLibraryPlatformHash> PlatformHashes;

	FShaderLibraryPlatformHash GetPlatformHash(int32 Index) const
	{
		return PlatformHashes.IsEmpty() ? FShaderLibraryPlatformHash() : PlatformHashes[Index];
	}
};

struct FShaderLibraryStageMetadata
{
	// Logical archive filename used for staging selection/rules; no bytecode file exists in Zen mode.
	FString Name;
	FName FormatName;
	FString Destination;
	int32 ChunkId = INDEX_NONE;
	FShaderLibraryMetadataState State;
};
#endif
