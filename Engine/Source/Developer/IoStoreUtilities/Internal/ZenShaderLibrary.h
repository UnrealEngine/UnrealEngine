// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Memory/CompositeBuffer.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryMetadata.h"
#include "Serialization/CompactBinary.h"

class FCbPackage;

// Bump when publication input encoding or the output recipe changes.
inline constexpr uint32 ZenShaderLibraryInputRecipe = 3;

struct FZenShaderLibraryOutput
{
	FIoHash InputHash;
	FString LibraryName;
	FName FormatName;
	uint32 ResourceHeaderSize = 0;
	FShaderLibraryMetadataState Reusable;
	TArray<FShaderLibraryStageMetadata> StageViews;
	TArray<FShaderHash> RequiredRuntimeMaps;
	TMap<FName, FIoHash> ConsumedPackageRecords;
	/** Ready complete original resources, keyed by raw hash; retained existing resources need no body. */
	TMap<FIoHash, FCompositeBuffer> ReadyResources;
};

/** Build one canonical live op, including ZLH5 and all direct retaining resource references. */
IOSTOREUTILITIES_API bool BuildZenShaderLibraryOp(const FZenShaderLibraryOutput& Output,
	const FCbObject* PublishedOp, FCbPackage& OutOp, bool& bOutUnchanged, FString& OutError);
IOSTOREUTILITIES_API bool LoadZenShaderLibraryMetadata(FMemoryView RawBytes,
	FZenShaderLibraryOutput& OutOutput, FString& OutError);
IOSTOREUTILITIES_API FString MakeZenShaderLibraryOpKey(const FString& LibraryName, FName FormatName);

