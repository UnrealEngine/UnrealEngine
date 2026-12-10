// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Memory/SharedBuffer.h"
#include "Templates/UniquePtr.h"

class FSerializedShaderArchive;

/**
 * Hash the platform compiler embedded in a shader's code (see IShaderFormat::GetPlatformShaderHash), published for a shader row.
 * Size 0 is unknown and never proves the shader has no platform hash; consumers must inspect the shader body. Bytes past Size are zero.
 */
struct FShaderLibraryPlatformHash
{
	static constexpr uint8 MaxSize = 16;

	uint8 Size = 0;
	uint8 Bytes[MaxSize] = {};

	bool IsKnown() const
	{
		return Size != 0;
	}
};

/** Resident metadata snapshot with explicit code reads. Keep the input and its source alive and unchanged during reads. */
class IShaderLibraryInput
{
public:
	virtual ~IShaderLibraryInput() = default;
	virtual const FSerializedShaderArchive& GetMetadata() const = 0;
	/** Resident metadata lookup; never reads shader code. Readers without published platform hashes keep this default. */
	virtual FShaderLibraryPlatformHash GetShaderPlatformHash(int32 ShaderIndex) const { return FShaderLibraryPlatformHash(); }
	/**
	 * Concurrent reads are supported; each call must use separate output arguments.
	 * OutCode has one slot per requested index, in request order. On failure, completed reads
	 * remain available; unread slots are null. Returned buffers retain their backing storage.
	 */
	virtual bool ReadShaderCode(TConstArrayView<int32> ShaderIndices, TArray<FSharedBuffer>& OutCode, FString& OutError) = 0;
};

/**
 * Reads requested file ranges in offset order. In editor-only-data builds, snapshots the optional
 * ShaderAssetInfo sidecar at open time. Reopen to observe metadata or sidecar changes.
 */
RENDERCORE_API TUniquePtr<IShaderLibraryInput> OpenOrdinaryShaderLibraryInput(
	const FString& FilePath, FString& OutError);

/** Whole-file source for consumers such as ASD. Code views retain the file buffer; no asset-info sidecar is loaded. */
RENDERCORE_API TUniquePtr<IShaderLibraryInput> OpenOrdinaryShaderLibraryInputWhole(
	const FString& FilePath, FString& OutError);
