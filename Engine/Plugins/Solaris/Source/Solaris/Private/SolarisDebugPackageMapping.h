// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h" // To define DLLIMPORT/DLLEXPORT before uLang Common is included
#include "uLang/Common/Text/UTF8String.h"

/**
 * Stores a snippet path as a package name and then a file path relative to that package directory
 */
struct FSolarisDebugSnippetPath
{
	FName               VersePackageName;
	uLang::CUTF8String  PackageRelativePath; // Normalized file path relative to the package root directory

	bool operator==(const FSolarisDebugSnippetPath& Other) const { return VersePackageName == Other.VersePackageName && PackageRelativePath == Other.PackageRelativePath; }
};

/**
 * Keeps track of the debug data of a single package
 */
struct FSolarisDebugPackageMapping
{
	// Map from verse package name to directory path on client
	TMap<FName, uLang::CUTF8String> PackageNameToClientDirPath;

	// Try to map a debug database path to a client file path, return empty string on failure
	uLang::CUTF8String MapPathToClient(FName VersePackageName, const uLang::CUTF8String& PackageRelativePath) const;

	// Try to map a client file path to a debug database path, return empty FName/empty string on failure
	FSolarisDebugSnippetPath MapPathFromClient(const uLang::CUTF8StringView& ClientPath) const;

	// Convert to a JSON/UTF8-encoded string
	AUTORTFM_DISABLE bool Serialize(TArray<uint8>& OutPackageMappingJsonUTF8) const;

	// Convert from a JSON/UTF8-encoded string
	AUTORTFM_DISABLE bool UnSerialize(const TArray<uint8>& PackageMappingJsonUTF8);
};

