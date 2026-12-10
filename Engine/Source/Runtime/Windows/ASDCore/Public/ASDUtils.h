// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FIoHash;

namespace ASDCore
{

/** Mirrors the fields D3D_SHADER_CACHE_APPLICATION_DESC carries. The canonical application-identity
 *  tuple shared across compile (SODB stamp), the job list, and the registration / D3D12RHI
 *  auto-register paths. Fill unspecified fields from the GetDefault* helpers below. */
struct FApplicationDesc
{
	FString AppName;
	FString ExeFilename;
	FString ExePath;
	FString EngineName;
	uint64  AppVersion    = 0;
	uint64  EngineVersion = 0;
};

//--------------------------------------------------------------------------------------------------
// Engine / application identity helpers
//
// Single source of truth for the default identity values written into D3D_SHADER_CACHE_APPLICATION_DESC
// (via ASDCore::FApplicationDesc). Shared between ASDTool's command-line entry points and the
// D3D12RHI auto-register path so a PSDB registered via either route produces the same
// (AppName, EngineName, AppVersion, EngineVersion) identity tuple at lookup time.
//--------------------------------------------------------------------------------------------------

/** Default EngineName used when the caller doesn't supply one. Returns
 *  "UnrealEngine<MAJOR>.<MINOR>" (e.g. "UnrealEngine5.9"). Patch is intentionally omitted so
 *  PSDB identity survives patch releases.
 *  TODO: confirm MAJOR.MINOR vs MAJOR.MINOR.PATCH granularity with the RHI/rendering team. */
ASDCORE_API FString GetDefaultEngineName();

/** Canonical AppVersion field for FApplicationDesc.
 *  Layout: bit 48 = sentinel, low 32 bits = engine changelist. */
ASDCORE_API uint64 GetDefaultAppVersion();

/** Canonical EngineVersion field for FApplicationDesc.
 *  Layout: (Major << 48) | (Minor << 32) | (Patch << 16). Changelist is not folded in --
 *  engine identity is M.m.p; CL belongs in AppVersion. */
ASDCORE_API uint64 GetDefaultEngineVersion();

/** Subdirectory of the install root where PSDBs live. Shared by ASDTool
 *  downloadpsdb (writer) and runtime auto-registration (reader). */
ASDCORE_API FString GetDefaultPSDBInstallSubdir();

/** Canonical PSDB directory for runtime auto-registration: <install_root>/<GetDefaultPSDBInstallSubdir()>, where
 *  install_root is the parent of FPaths::ProjectDir(). Only empty if ProjectDir() itself is empty;
 *  ProjectDir() falls back to an engine-relative path when no project is loaded, so callers must
 *  not read an empty return as "no project". */
ASDCORE_API FString GetDefaultPSDBDirectory();

/** Replace every filesystem-unsafe character in an adapter family name with '_' so the result can
 *  be used as a directory name. Shared by the compile side (PSDB output layout), downloadpsdb (the
 *  download wildcard) and registerpsdb (lookup), so all three agree on the on-disk name -- changing
 *  the mapping invalidates the paths inside already-published builds. */
ASDCORE_API FString SanitizeAdapterFamilyName(const FString& RawName);

/** Resolve the platform write path and atomically replace it through a sibling .atomic.tmp.
 *  Does not override read-only destinations or guarantee power-loss durability. Input remains
 *  caller-owned; callers must serialize all temp-file operations on the same physical path. */
ASDCORE_API bool WriteBufferToFileAtomically(TArrayView64<const uint8> Bytes, const FString& FilePath);

/** Streaming BLAKE3 over a file's contents. Reads in chunks so multi-gigabyte PSDBs never materialize in memory. */
ASDCORE_API bool HashFileContents(const FString& FilePath, FIoHash& OutHash, int64& OutSize);

/** Resolves this boot's PSDB base path, the publish directory relative to every CDN root (e.g.
 *  "asd/<artifact>/<build>"), without a trailing '/': the -ASDBasePath= override first, then the
 *  packaged ASD.ini PSDBBasePath. The override is compiled out in shipping. An override that fails
 *  validation returns empty instead of falling back to ASD.ini, so a mistyped override cannot
 *  silently pass against the packaged path. Empty means "nothing published", not an error.
 *
 *  Layout under the base path:
 *  - <base>/manifest.json: the default manifest, for the Global library and shaders no library claims. A
 *    per-library build has none when that group is empty.
 *  - <base>/<library>/manifest.json: a shader library's own manifest, only in builds made with library
 *    manifests (ASD.ini PSDBLibraryManifests). */
ASDCORE_API FString ResolvePSDBBasePath();

/** True when this build publishes a manifest per shader library (ASD.ini PSDBLibraryManifests). Non-shipping:
 *  -ASDLibraryManifests=<bool> overrides it, for test publishes reached through -ASDBasePath=. */
ASDCORE_API bool ArePSDBLibraryManifestsPublished();

/** True when Name can name a shader library in a per-library publish: [A-Za-z0-9_-] only and not a Windows device
 *  name (CON, NUL, COM1, ...). It becomes a folder under the publish directory, locally and on the CDN, so it never
 *  reaches another folder or the default manifest's files. ASDTool and the runtime both use this rule. */
ASDCORE_API bool IsValidPSDBLibraryName(const FString& Name);

/** Path of a manifest under BasePath (see ResolvePSDBBasePath): the default manifest for an empty
 *  LibraryName, otherwise that shader library's manifest. Empty when BasePath is empty or LibraryName is not
 *  valid (see IsValidPSDBLibraryName). */
ASDCORE_API FString GetPSDBManifestPath(const FString& BasePath, const FString& LibraryName);

} // namespace ASDCore
