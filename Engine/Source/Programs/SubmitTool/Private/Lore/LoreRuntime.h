// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Loads and initialises the Lore SDK for the Lore provider only, so a Perforce session never touches
// the library. Mirrors the LoreCore module startup (allocator, version check, thread limit, log
// routing), which a program built without the engine never runs, but reports a version mismatch or a
// missing library as an error instead of asserting.
class FLoreRuntime
{
public:
	// Loads the library and initialises the SDK on the first call; later calls return the first
	// outcome. False with OutError when this build or this machine cannot run Lore.
	static bool Initialize(FString& OutError);
	static bool IsInitialized();
	// Calls lore_shutdown when Initialize succeeded and no operation was abandoned while still running.
	static void Shutdown();
	// A LoreCore operation was left running at shutdown; lore_shutdown is then skipped.
	static void NoteAbandonedOperation();
	// For operations nobody waits for at shutdown: while one is between TryBeginOperation (false when the
	// SDK is not initialised, nothing to end then) and EndOperation, Shutdown skips lore_shutdown.
	static bool TryBeginOperation();
	static void EndOperation();

	// The Lore SDK is compiled into this binary.
	static bool IsCompiledIn();
	// File name of the Lore library this build loads, or empty when Lore is compiled out.
	static FString GetLibraryName();

	// Why InBinaryVersion (lore_version) cannot serve a build made against InHeaderVersion
	// (LORE_INTERFACE_VERSION), or empty when it can.
	static FString EvaluateVersion(const FString& InBinaryVersion, const FString& InHeaderVersion);
};
