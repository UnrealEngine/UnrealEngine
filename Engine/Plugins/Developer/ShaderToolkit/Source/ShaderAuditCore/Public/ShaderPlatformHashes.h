// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Hash/ShaderHash.h"
#include "UObject/NameTypes.h"

class FShaderBytecodeDatabase;
struct FShaderAuditSession;

namespace UE::ShaderAudit
{
	struct FShaderPlatformHash
	{
		FShaderHash OutputHash;
		TArray<uint8> PlatformHash;
		/** Packed entries only (see IShaderFormat::GetPackedShaderKey): hash of the secondary compile. Its symbol names follow the primary ones in SymbolNames. */
		TArray<uint8> PlatformHashSecondary;
		TArray<FString> SymbolNames;
	};

	/**
	 * Hashes each shader with the format of its archive (from the archive file name). Unparseable shaders and shaders of unsupported formats are omitted.
	 * Returns false if no archive has a supported format, or if a shader of the database could not be read or decompressed. Game thread: may load the shader format modules.
	 */
	SHADERAUDITCORE_API bool ComputePlatformShaderHashes(
		const FShaderBytecodeDatabase& Database,
		TConstArrayView<FShaderHash> Hashes,
		TArray<FShaderPlatformHash>& Out);

	/**
	 * First adds every shader of the bytecode database the SHK doesn't list as a unique shader with FirstEntryIdx INDEX_NONE,
	 * and refills CompressedSize, UncompressedSize and ArchiveCount of all database shaders (call again after importing more archives).
	 * Then fills PlatformHash and PlatformHashSecondary of the session's unique shaders from the .platformhashes file next to the first archive,
	 * or hashes every shader of the database (seconds on big libraries) and saves the file.
	 * Returns false without a bytecode database or if no archive has a supported format. Game thread: the first call loads the shader format modules.
	 */
	SHADERAUDITCORE_API bool LoadOrComputePlatformHashes(FShaderAuditSession& Session);

	/** Unique shaders of the session whose primary or secondary platform hash is in PlatformHashes, with their symbol names. */
	SHADERAUDITCORE_API void FindShadersByPlatformHash(
		const FShaderAuditSession& Session,
		TConstArrayView<TArray<uint8>> PlatformHashes,
		TArray<FShaderPlatformHash>& Out);
}
