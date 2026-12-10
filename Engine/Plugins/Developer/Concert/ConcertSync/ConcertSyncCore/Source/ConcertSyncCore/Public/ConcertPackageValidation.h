// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

#define UE_API CONCERTSYNCCORE_API

class FName;
struct FConcertPackageInfo;

/**
 * Validation for package metadata received from a remote Concert endpoint.
 *
 * Package names, file extensions and file ids sent by peers end up in filesystem paths on both the server
 * (session database blobs) and the client (content files). A malicious peer can build these structs directly,
 * so every remotely supplied value must pass through these checks before it reaches a filesystem write,
 * delete or rename.
 */
namespace UE::ConcertSyncCore::PackageValidation
{
	/**
	 * Checks the text of a remote package name against the long package name grammar (leading '/', no '//',
	 * no trailing '/', no '.', '\', ':' or other invalid characters), requires a name below the root (so a bare
	 * root such as "/Game" is rejected) and rejects any '..' segment.
	 * Does not require the root to be mounted, so it is usable on a server that has no client content roots.
	 */
	UE_API bool IsValidRemotePackageName(FName PackageName, FString* OutReason = nullptr);

	/**
	 * Checks every field of a remote package info that can reach a filesystem path: PackageName,
	 * NewPackageName (when set), PackageFileExtension (empty, .uasset or .umap) and PackageUpdateType.
	 */
	UE_API bool IsValidRemotePackageInfo(const FConcertPackageInfo& PackageInfo, FString* OutReason = nullptr);

	/**
	 * Lexically resolves Path and Directory to absolute paths and returns true if Path is strictly under Directory.
	 * Unlike FPaths::IsUnderDirectory alone, a path whose '..' segments cannot be fully collapsed is rejected, and on
	 * platforms where '\' is not a path separator a Path containing '\' is rejected, because path normalization would
	 * otherwise treat it as a separator the filesystem does not see.
	 * The check is lexical: links inside Directory are not resolved. Remote endpoints can only supply names, not create
	 * links, so a link would have to be planted by someone who already has local filesystem access.
	 */
	UE_API bool IsPathUnderDirectory(const FString& Path, const FString& Directory);

	/**
	 * Converts a remote package name to its on-disk filename and checks that the filename stays inside the content
	 * directory of the mount point that owns the package. Returns false if the name is invalid, the root is not
	 * mounted, the extension contains a path separator, or the resolved file escapes the mount point.
	 */
	UE_API bool TryGetContainedPackageFilename(FName PackageName, const FString& Extension, FString& OutFilename);
}

#undef UE_API
