// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	struct FShaderHashResolution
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
		/** Hash the platform compiler embedded in the code, and the ShaderSymbols file names built from it. Empty if unsupported. */
		TArray<uint8> PlatformHash;
		/** Packed entries only (see IShaderFormat::GetPackedShaderKey): hash of the secondary compile. */
		TArray<uint8> PlatformHashSecondary;
		TArray<FString> SymbolNames;
	};

	/** Synchronous game-thread lookup; asset info is read only for archives containing a requested hash. */
	SHADERAUDITCORE_API TArray<FShaderHashResolution> ResolveShaderHashes(const FShaderAuditSession& Session, TConstArrayView<FShaderHash> Hashes);

	/** Accepts hex hashes separated by whitespace, commas or '+', including shader-preload log lines. Duplicates are removed. */
	SHADERAUDITCORE_API TArray<FShaderHash> ParseShaderHashes(const FString& Text);

	/** Same separators; returns every even-length hex token as bytes (platform hashes, e.g. from a GPU crash dump). */
	SHADERAUDITCORE_API TArray<TArray<uint8>> ParsePlatformShaderHashes(const FString& Text);
}

