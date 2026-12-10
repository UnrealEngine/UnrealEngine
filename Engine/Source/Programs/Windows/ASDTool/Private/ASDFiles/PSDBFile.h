// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Utils/ASDD3D12Utils.h"   // pulls d3d12.h + d3d12compiler.h (D3D12_COMPILER_VALUE_TYPE, D3D12_APPLICATION_DESC)

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// FPSDBEntry  -- A single PSO read from / written to a PSDB. Lossless w.r.t. the four content
// tables (groupkeys, groups, keys, vals): all IHV-emitted bytes plus the bookkeeping needed
// to round-trip them. Also the unit shipped in/out of the DDC (one FPSDBEntry == one
// FCacheRecord).
//--------------------------------------------------------------------------------------------------

struct FPSDBEntry
{
	TArray<uint8>                     GroupKey;     // groupkeys.key -- typically 8 bytes
	uint32                            GroupVersion = 0; // groupkeys.version
	TArray<TArray<uint8>>             ValueKeys;    // keys.key (parallel to Values, computed by IHV)
	TArray<D3D12_COMPILER_VALUE_TYPE> Types;        // vals.type
	TArray<TArray<uint8>>             Values;       // vals.value -- typically OBJECT_CODE + METADATA
};

//--------------------------------------------------------------------------------------------------
// FPSDBMetadata  -- compiler_id + app_id rows. Required for write.
//--------------------------------------------------------------------------------------------------

struct FPSDBMetadata
{
	// app_id row. ExeFilename maps to SQL column `exe_path` -- Microsoft's PSDB schema
	// stores a filename there; we keep the column name for runtime compat.
	FString ExeFilename;
	FString AppName;
	FString EngineName;
	uint64  AppVersion        = 0;
	uint64  EngineVersion     = 0;
	uint64  AppProfileVersion = 0;

	// compiler_id row
	uint64  Abi             = 0;
	uint64  CompilerVersion = 0;
	FString Family;
};

//--------------------------------------------------------------------------------------------------
// EPSDBBackend  -- Selects which read/write code path is used. Two backends:
//   Sql    -- direct SQLite (default; fast; supports both read and write).
//   D3D12  -- IHV compiler API (CreateCompilerCacheSession / StoreValue / StoreGroupValueKeys).
//             Read is NOT supported on this backend (no group enumeration in the IHV API).
//
// AppDesc validation gotcha for D3D12: re-opening an existing PSDB requires the AppDesc passed
// at session-open to match the stored app_id row, or the call returns E_INVALIDARG. Write mode
// is unconstrained (fresh file).
//--------------------------------------------------------------------------------------------------

enum class EPSDBBackend : uint8 { Sql, D3D12 };

/** Physical row order of a SQL PSDB image. Both layouts hold the same keys, values and group
 *  associations; Grouped renumbers row ids and orders value keys by their object code so similar
 *  shader binaries sit next to each other, which compresses better. */
enum class EPSDBValueLayout : uint8
{
	InsertionOrder,
	Grouped,
};

//--------------------------------------------------------------------------------------------------
// Public API
//--------------------------------------------------------------------------------------------------

/** Configuration the D3D12 backend needs to open a session. Ignored by the Sql backend. */
struct FPSDBD3D12Config
{
	FString                CompilerDllPath;     // Path to D3D12StateObjectCompiler.dll
	FString                PluginDllPath;       // Path to the IHV compiler plugin DLL
	FString                AdapterFamilyName;   // e.g. "AMD_NAVI48_gfx1201"
	uint64                 ABIVersion = 0;
	D3D12_APPLICATION_DESC AppDesc    = {};
};

/** Write metadata + all entries to Path. Overwrites any existing file. Returns true on success.
 *  ValueKeys, Values, and Types must have equal counts in every entry; malformed input
 *  returns false before touching Path. For Backend=D3D12, D3D12Config must be non-null. */
bool WritePSDBEntries(
	const FString&                  Path,
	EPSDBBackend                    Backend,
	const FPSDBMetadata&            Meta,
	TConstArrayView<FPSDBEntry>     Entries,
	const FPSDBD3D12Config*         D3D12Config = nullptr);

/** Read entries and available metadata from Path with a read-only SQL connection.
 *  Incomplete metadata is warning-only; entry read failures return false.
 *  Backend=D3D12 is not supported; use Backend=Sql for reads. */
bool ReadPSDBEntries(
	const FString&        Path,
	EPSDBBackend          Backend,
	FPSDBMetadata&        OutMeta,
	TArray<FPSDBEntry>&   OutEntries);

/** Read only the group keys that have stored values (the keys ReadPSDBEntries would return),
 *  without loading any value blobs. Uses a read-only SQL connection. */
bool ReadPSDBGroupKeys(
	const FString&           Path,
	TArray<TArray<uint8>>&   OutGroupKeys);

/** Serialize SQL PSDB metadata and entries to an owned SQLite database image.
 *  ValueKeys, Values, and Types must have equal counts in every entry. Output is cleared
 *  before validation. Large payloads are built in a temporary file under TempDirectory, then
 *  loaded into memory; TempDirectory must be non-empty for those. */
bool WritePSDBEntriesToMemory(
	const FPSDBMetadata&            Meta,
	TConstArrayView<FPSDBEntry>     Entries,
	const FString&                  TempDirectory,
	TArray64<uint8>&                OutPSDBBytes,
	EPSDBValueLayout                ValueLayout = EPSDBValueLayout::InsertionOrder);

/** Read a standalone rollback-mode SQLite image owned by the caller. WAL images are rejected.
 *  Bytes are borrowed read-only and must remain alive and unchanged until this call returns.
 *  Returned entries own their data; no reference to the input image escapes. */
bool ReadPSDBEntriesFromMemory(
	TConstArrayView64<uint8>        PSDBBytes,
	FPSDBMetadata&                  OutMeta,
	TArray<FPSDBEntry>&             OutEntries);

/** Finalize and validate a compiled PSDB for standalone capture. Mutates its journal mode.
 *  The compiler must be closed and callers must serialize access to Path. Missing or malformed
 *  output fails; a schema-valid PSDB with zero entries succeeds. OutError describes failure. */
bool FinalizeCompiledPSDB(const FString& Path, FString& OutError);

/** Read PSDB metadata only. Returns false on read or schema failure; OutMeta may contain
 *  partially-read fields when the function returns false. */
bool ReadPSDBMetadata(
	const FString&        Path,
	FPSDBMetadata&        OutMeta);

} // namespace ASDTool
