// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Hash/ShaderHash.h"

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

/** Group that receives everything without a library SODB of its own: the global library and shaders in no library. */
inline const TCHAR* const SharedGroupName = TEXT("Shared");

/** ShaderLibraryAssignment version this reader understands. */
inline constexpr int32 LibraryAssignmentVersion = 1;

/**
 * True when Name can be used as a SODB base name and a per-library folder name: only [A-Za-z0-9_.-], no leading
 * or trailing dot (so never '.' or '..') and no Windows device name (CON, NUL, COM1, ...).
 */
bool IsSafeGroupFileName(const FString& Name);

/** Parses one 16-character hex hash. Returns false on any other length or a non-hex character. */
bool TryParseShaderHash(FStringView Text, FShaderHash& OutHash);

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
};

/**
 * True when the library's shaders go to the Shared group instead of a group of its own: only the global
 * library. Encrypted libraries keep their own group; it is only fetched once the library mounts.
 */
bool IsSharedLibrary(const FLibraryAssignment& Library);

/**
 * Parses a library assignment. Fails on a version mismatch, a missing field, a malformed hash, an invalid
 * library name (see IsSafeGroupFileName, plus the reserved Shared name) or two names differing only in case.
 */
bool ParseLibraryAssignment(const FString& JsonText, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError);

/** Reads and parses a library assignment file. */
bool LoadLibraryAssignment(const FString& Path, FString& OutFormatAndPlatform, TArray<FLibraryAssignment>& OutLibraries, FString& OutError);

/**
 * Turns libraries into SODB group hash sets: one per library that is not shared, plus SharedGroupName holding
 * every shader of the shared libraries. Shaders in several libraries are in every matching set.
 */
void BuildLibraryGroups(TConstArrayView<FLibraryAssignment> Libraries, TMap<FString, TSet<FShaderHash>>& OutGroups);

} // namespace ASDTool::ShaderIndex
