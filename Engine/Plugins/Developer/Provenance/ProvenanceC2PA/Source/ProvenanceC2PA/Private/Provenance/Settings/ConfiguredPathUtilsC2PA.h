// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

/** Converts between the file paths stored in the C2PA settings and the absolute paths the files are read from. */
namespace UE::ProvenanceC2PA::ConfiguredPathUtils
{
/** @return InPath as an absolute path. A relative InPath is resolved against the project directory. */
FString ToAbsolute(const FString& InPath);

/** @return InAbsolutePath relative to the project directory if it lies inside it, otherwise unchanged. */
FString ToConfigured(const FString& InAbsolutePath);
}
