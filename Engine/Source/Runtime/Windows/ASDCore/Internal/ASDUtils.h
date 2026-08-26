// Copyright Epic Games, Inc. All Rights Reserved.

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

/** Subdir under the install root where PSDBs live (".egstore/ASD"). Shared by ASDTool
 *  downloadpsdb (writer) and runtime auto-registration (reader). */
ASDCORE_API FString GetDefaultPSDBInstallSubdir();

/** Canonical PSDB directory for runtime auto-registration: <install_root>/.egstore/ASD, where
 *  install_root is the parent of FPaths::ProjectDir(). Only empty if ProjectDir() itself is empty;
 *  ProjectDir() falls back to an engine-relative path when no project is loaded, so callers must
 *  not read an empty return as "no project". */
ASDCORE_API FString GetDefaultPSDBDirectory();

/** Replace every filesystem-unsafe character in an adapter family name with '_' so the result can
 *  be used as a directory name. Shared by the compile side (PSDB output layout), downloadpsdb (the
 *  download wildcard) and registerpsdb (lookup), so all three agree on the on-disk name -- changing
 *  the mapping invalidates the paths inside already-published builds. */
ASDCORE_API FString SanitizeAdapterFamilyName(const FString& RawName);

/** Streaming BLAKE3 over a file's contents. Reads in chunks so multi-gigabyte PSDBs never materialize in memory. */
ASDCORE_API bool HashFileContents(const FString& FilePath, FIoHash& OutHash, int64& OutSize);

/** Accept only an absolute https URL. Applied to both the packaged ASD.ini value and any
 *  command-line override so the transport policy cannot be widened from outside. */
ASDCORE_API bool IsAllowedPSDBManifestUrl(const FString& ManifestUrl);

/** Read the packaged ASD.ini manifest URL. Returns empty when it is absent or invalid. */
ASDCORE_API FString GetConfiguredPSDBManifestUrl();

} // namespace ASDCore
