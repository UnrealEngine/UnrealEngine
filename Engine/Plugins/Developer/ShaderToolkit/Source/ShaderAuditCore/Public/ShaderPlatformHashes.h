// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 * Adds archive-only shaders to the session and fills database shader sizes and platform hashes.
	 * File-backed databases use a .platformhashes sidecar next to the first archive, computing and saving
	 * hashes for the whole database on a cache miss. Non-file databases compute hashes without a sidecar.
	 * Publishes refreshed rows and hashes before notifying views; indices remain unchanged while preparation pumps progress.
	 * Returns false without a bytecode database or if no archive has a supported format. Game thread: the first call loads the shader format modules.
	 */
	SHADERAUDITCORE_API bool LoadOrComputePlatformHashes(FShaderAuditSession& Session);

	/** Unique shaders of the session whose primary or secondary platform hash is in PlatformHashes, with their symbol names. */
	SHADERAUDITCORE_API void FindShadersByPlatformHash(
		const FShaderAuditSession& Session,
		TConstArrayView<TArray<uint8>> PlatformHashes,
		TArray<FShaderPlatformHash>& Out);
}
