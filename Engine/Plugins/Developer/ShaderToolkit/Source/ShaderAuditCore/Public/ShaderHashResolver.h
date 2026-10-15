// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Hash/ShaderHash.h"
#include "UObject/NameTypes.h"

struct FShaderAuditSession;

namespace UE::ShaderAudit
{
	enum class EShaderHashSource : uint8
	{
		StableKey,
		ShaderMapAssetInfo,
		ShaderMapSiblings,
		ArchiveOnly,
		NotFound
	};

	struct SHADERAUDITCORE_API FShaderHashResolution
	{
		FShaderHash Hash;
		EShaderHashSource Source = EShaderHashSource::NotFound;
		int32 Frequency = INDEX_NONE;
		uint32 CompressedSize = 0;
		TArray<FString> Archives;
		TArray<FShaderHash> ShaderMapHashes;
		TArray<FName> AssetPaths;
		/** Indices into the resolving session's StableShaderKeyAndValueArray; excludes this hash. */
		TArray<int32> SiblingStableKeyIndices;
	};

	/** Synchronous game-thread lookup; asset info is read only for archives containing a requested hash. */
	SHADERAUDITCORE_API TArray<FShaderHashResolution> ResolveShaderHashes(const FShaderAuditSession& Session, TConstArrayView<FShaderHash> Hashes);

	/** Accepts hex hashes separated by whitespace, commas or '+', including shader-preload log lines. Duplicates are removed. */
	SHADERAUDITCORE_API TArray<FShaderHash> ParseShaderHashes(const FString& Text);
}

