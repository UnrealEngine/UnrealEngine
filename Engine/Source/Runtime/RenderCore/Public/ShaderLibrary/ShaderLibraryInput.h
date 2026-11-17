// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Memory/SharedBuffer.h"
#include "Templates/UniquePtr.h"

class FSerializedShaderArchive;

/** Resident metadata snapshot with explicit code reads. Keep the input and its source alive and unchanged during reads. */
class IShaderLibraryInput
{
public:
	virtual ~IShaderLibraryInput() = default;
	virtual const FSerializedShaderArchive& GetMetadata() const = 0;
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
