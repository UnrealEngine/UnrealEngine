// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Hash/ShaderHash.h"
#include "IO/IoHash.h"

/** Identity of an exact original contributed or installed DDC resource. */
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
#include "UObject/NameTypes.h"

/** Complete metadata and exact selected identities of one effective library or Stage view. */
struct FShaderLibraryMetadataState
{
	FSerializedShaderArchive Metadata;
	TArray<FShaderLibraryResourceDescriptor> SelectedResources;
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
