// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BenchmarkProject.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"

/** Controls how a .vproject on disk is turned into a benchmarkable project. */
struct FVProjectBenchmarkProjectOptions
{
	// Display name used for the results table/JSON. Defaults to the .vproject's clean filename when empty.
	FString Name;

	// Writable directory that receives the resolved (absolute-dirPath) copy of the .vproject the engine loader reads.
	// Kept out of the source project so the on-disk project is never mutated. Defaults to the .vproject's directory.
	FString ScratchDir;

	// Pre-create empty in-memory UObject UPackages for every external package before code generation. Needed when the
	// external packages' real C++ modules are NOT loaded (the engine-free synthetic Program), so the linker's package
	// lookup is satisfied without pulling in the real modules. Leave false when the real native modules ARE loaded (a full
	// editor), where loading them creates the real packages and an empty shadow would break codegen.
	bool bPreCreateExternalPackages = false;
};

/**
 * Loads a .vproject (its package graph plus the referenced source and .digest.verse files) as an IBenchmarkProject.
 * Packages marked External are supplied as prebuilt digests and never recompiled; only source packages compile.
 * Scenarios edit one source file on disk and reload; the original content is restored on destruction. Returns null
 * and sets OutError on failure.
 */
VERSECOMPILEBENCHCORE_API TUniquePtr<IBenchmarkProject> LoadVProjectBenchmarkProject(const FString& VProjectPath, const FVProjectBenchmarkProjectOptions& Options, FString& OutError);
