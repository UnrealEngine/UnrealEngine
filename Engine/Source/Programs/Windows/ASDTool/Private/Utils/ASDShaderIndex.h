// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Hash/ShaderHash.h"
#include "IO/IoChunkId.h"

//--------------------------------------------------------------------------------------------------
// Shader library assignment reader for generatesodb -LibraryAssignment.
//
// A library assignment is ShaderLibraryAssignment-<FormatAndPlatform>.json, written by IoStore
// staging (-WriteShaderLibraryAssignment) into the build's Metadata/ChunkManifest. It lists every
// converted shader library with its flags and shader hashes, after chunk assignment, parent dedup
// and IAD promotion, so it is exactly what each library ships with.
//--------------------------------------------------------------------------------------------------

namespace ASDTool::ShaderIndex
{

/** Group that receives everything without a library SODB of its own: the global library and shaders in no library.
 *  Single mode puts every shader in it. It publishes the default manifest, at the root of the output and the CDN
 *  base path. */
inline const TCHAR* const DefaultGroupName = TEXT("default");

/** Newest ShaderLibraryAssignment version this reader understands. Version 1 has no shader groups. */
inline constexpr int32 LibraryAssignmentVersion = 2;
inline constexpr int32 MinLibraryAssignmentVersion = 1;
/** First ShaderLibraryAssignment version with shader groups. */
inline constexpr int32 LibraryAssignmentGroupsVersion = 2;

/**
 * Publish directory of a group, relative to the output root and the CDN base path: empty for DefaultGroupName,
 * otherwise the group name. The only place that maps the default group to the root.
 */
FString GetLibraryPublishDir(const FString& GroupName);

/** Root / Dir for a dir from GetLibraryPublishDir: Root itself, without a trailing '/', for the default group. */
FString GetPublishDirPath(const FString& Root, const FString& Dir);

/** Parses one 16-character hex hash. Returns false on any other length or a non-hex character. */
bool TryParseShaderHash(FStringView Text, FShaderHash& OutHash);

/** One IoStore shader group of a library: the chunk the runtime installs and the shaders it holds. */
struct FShaderGroupAssignment
{
	/** Runtime chunk id of the group, as the library header ships it (library-scoped when scoping is on). */
	FIoChunkId ChunkId;
	/** Indices into FLibraryAssignment::Shaders. */
	TArray<int32> ShaderIndices;
};

/** One converted shader library from a library assignment file. */
struct FLibraryAssignment
{
	FString Name;
	FString CodeContainer;
	bool bIsGlobal = false;
	bool bIsIAD = false;
	bool bIsOnDemand = false;
	bool bIsEncrypted = false;
	int32 NumShaderMaps = 0;
	TArray<FShaderHash> Shaders;
	/** Empty for a version 1 file. */
	TArray<FShaderGroupAssignment> Groups;
};

/**
 * True when the library's shaders go to the default group instead of a group of its own: only the global
 * library. Encrypted libraries keep their own group; it is only fetched once the library mounts.
 */
bool IsDefaultGroupLibrary(const FLibraryAssignment& Library);

/**
 * Parses a library assignment. Fails on a version mismatch, a missing field, a malformed hash, an invalid
 * library name (ASDCore::IsValidPSDBLibraryName, or the reserved DefaultGroupName) or two names differing only in case.
 */
bool ParseLibraryAssignment(const FString& JsonText, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError, int32* OutVersion = nullptr);

/** Reads and parses a library assignment file. */
bool LoadLibraryAssignment(const FString& Path, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError, int32* OutVersion = nullptr);

/**
 * Turns libraries into SODB group hash sets: one per library that is not in the default group, plus
 * DefaultGroupName holding every shader of the default group's libraries. Shaders in several libraries are in
 * every matching set.
 */
void BuildLibraryGroups(TConstArrayView<FLibraryAssignment> Libraries, TMap<FString, TSet<FShaderHash>>& OutGroups);

} // namespace ASDTool::ShaderIndex
