// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/ShaderColumnFormat.h"
#include "HAL/CriticalSection.h"
#include "IShaderRuntimeMaterializer.h"

class FShaderColumnWriter
{
public:
	SHADERRUNTIME_API int32 ColumnIndex(uint64 Key);

	SHADERRUNTIME_API TArray<uint8>& Column(uint64 Key);

	SHADERRUNTIME_API void Value(uint64 Key, uint64 InValue);

	SHADERRUNTIME_API void Delta(uint64 Key, uint64 InValue);

	SHADERRUNTIME_API void Bytes(uint64 Key, const void* Ptr, int64 Count);

	SHADERRUNTIME_API void BeginShader();

	SHADERRUNTIME_API void Finish(int32 ShaderCount, TArray<uint8>& Out) const;

private:
	/** Column index by key */
	TMap<uint64, int32> Index;

	/** Key per column */
	TArray<uint64> Keys;

	/** Bytes per column */
	TArray<TArray<uint8>> Data;

	/** Last value per delta column */
	TArray<uint64> Last;
};

struct FShaderColumnCursors
{
	SHADERRUNTIME_API int32 FindColumn(uint64 Key) const;

	SHADERRUNTIME_API FShaderColumnCursor* Find(uint64 Key);

	SHADERRUNTIME_API void ResetDeltas();

	/** Column cursors in payload order */
	FShaderColumnCursor* Columns = nullptr;

	/** Column keys in payload order */
	const uint64* Keys = nullptr;

	/** Columns in the group */
	int32 ColumnCount = 0;
};

struct FShaderColumnGroupState
{
	SHADERRUNTIME_API FShaderColumnGroupState();

	SHADERRUNTIME_API ~FShaderColumnGroupState();

	SHADERRUNTIME_API int64 GetBytes() const;

	SHADERRUNTIME_API bool ClaimIndexing();

	SHADERRUNTIME_API void ReleaseIndexing(bool bIndexedNow);

	SHADERRUNTIME_API bool IsIndexed() const;

	SHADERRUNTIME_API void AddEntry(int32 Ordinal, const FShaderColumnCursors& Cursors, const uint8* Base);

	SHADERRUNTIME_API const FShaderColumnCursorEntry* FindEntry(int32 Ordinal) const;

	/** Guards the entries and the flags */
	mutable FCriticalSection Lock;

	/** Directory shared by every creation of the group */
	FShaderColumnDirectory Directory;

	/** Cursor positions per ordinal */
	TArray<TUniquePtr<FShaderColumnCursorEntry>> Entries;

	/** Whether a walk recorded every ordinal */
	bool bIndexed = false;

	/** Whether a walk is recording now */
	bool bIndexing = false;

	/** Bytes held by the entries */
	int64 Bytes = 0;

	/** Bytes the entries are expected to reach */
	int64 ReservedBytes = 0;

	/** Lookup cache of the materializer that reads the group */
	TUniquePtr<IShaderColumnFormatCache> FormatCache;
};

class FShaderColumnGroup
{
public:
	static SHADERRUNTIME_API int32 GetShaderCount(TConstArrayView<uint8> Group);

	static SHADERRUNTIME_API int64 EstimateStateBytes(int32 ShaderCount);

	static SHADERRUNTIME_API bool Layout(TConstArrayView<FShaderRuntimeGroupShader> Shaders, IShaderRuntimeMaterializer& Materializer, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out);

	static SHADERRUNTIME_API bool Index(TConstArrayView<uint8> Group, FShaderColumnGroupState& State, IShaderRuntimeMaterializer& Materializer);

	static SHADERRUNTIME_API bool Materialize(TConstArrayView<uint8> Group, int32 ShaderIndex, FShaderColumnGroupState* State, IShaderRuntimeMaterializer& Materializer, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out);
};
