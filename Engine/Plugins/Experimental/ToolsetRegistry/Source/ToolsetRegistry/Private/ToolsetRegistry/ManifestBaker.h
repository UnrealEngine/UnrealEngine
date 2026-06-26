// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetRegistryManifest.h"

class UClass;
class UFunction;

#if WITH_EDITOR
namespace UE::ToolsetRegistry
{
	/// Bakes a single UFunction into an FToolsetToolManifestEntry. Captures the per-function
	/// JSON schema and the per-parameter atoms (default value, world-context param name).
	/// Reads UFunction reflection metadata, which only exists in editor builds (WITH_METADATA);
	/// in cooked builds the returned entry will be empty. Used by FToolsetManifestBaker at
	/// editor / cook time, and by test helpers that build entries from arbitrary fixture
	/// UFunctions. Does NOT check AICallable.
	FToolsetToolManifestEntry BakeEntryForToolFunction(UFunction* Function);

	/// Bakes a single UToolsetDefinition subclass into an FToolsetManifestEntry by walking its
	/// AICallable UFunctions and reading their metadata. Same editor-time-only semantics as
	/// BakeEntryForToolFunction; returns an empty entry (no Tools) if the class has no
	/// AICallable functions.
	TOOLSETREGISTRY_API FToolsetManifestEntry BakeEntryForToolsetClass(UClass* Class);
}
#endif
