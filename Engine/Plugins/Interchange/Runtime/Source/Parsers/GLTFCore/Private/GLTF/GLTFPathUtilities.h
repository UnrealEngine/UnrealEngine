// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GLTFLogger.h"

namespace GLTF
{
	/**
	 * Resolves an external resource URI (buffer / image / IES profile / ...) against the
	 * glTF's base directory and rejects any URI that cannot be resolved safely: an empty URI,
	 * one with no base directory to resolve against (e.g. a glTF parsed from an in-memory buffer,
	 * or a source path with no directory component), or one that escapes the base directory via
	 * path traversal.
	 */
	bool ResolveExternalResourcePath(const FString& BaseDirectory, const FString& DecodedURI, const FText& ResourceType, TArray<FLogMessage>& Messages, FString& OutFullPath);
}  // namespace GLTF
