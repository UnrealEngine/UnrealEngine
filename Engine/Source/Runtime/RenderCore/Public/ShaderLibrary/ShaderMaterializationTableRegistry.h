// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIShaderPlatform.h"
#include "ShaderLibrary/Dictionary/ShaderDictionaryDecoder.h"

class IShaderRuntimeMaterializer;
struct FShaderRuntimeCanonicalTable;
class FIoDispatcher;

struct FShaderMaterializationTable
{
	RENDERCORE_API ~FShaderMaterializationTable();

	bool HasDictionary() const { return Decoder.IsValid(); }

	RENDERCORE_API bool DecompressGroup(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize);

	/** Owning materializer */
	IShaderRuntimeMaterializer* Materializer = nullptr;

	/** Canonical table */
	FShaderRuntimeCanonicalTable* CanonicalTable = nullptr;

	/** Decoder of the groups compressed against the dictionary, null without one */
	TUniquePtr<FShaderDictionaryDecoder> Decoder;
};

namespace ShaderMaterializationChunk
{
	RENDERCORE_API void Write(TConstArrayView<uint8> Table, TConstArrayView<uint8> Dictionary, TArray<uint8>& Out);

	RENDERCORE_API bool Read(TConstArrayView<uint8> Chunk, TConstArrayView<uint8>& OutTable, TConstArrayView<uint8>& OutDictionary);

	RENDERCORE_API void PadDictionary(TArray<uint8>& InOutDictionary);
}

class FShaderMaterializationTableRegistry
{
public:
	/** Get the instance */
	RENDERCORE_API static FShaderMaterializationTableRegistry& Get();

	/** Find or load a table */
	RENDERCORE_API TSharedPtr<FShaderMaterializationTable> FindOrLoadTable(EShaderPlatform Platform, FIoDispatcher& IoDispatcher);

private:
	/** Shared lock */
	FCriticalSection Lock;
	
	/** All existing tables */
	TMap<EShaderPlatform, TWeakPtr<FShaderMaterializationTable>> Tables;
};
