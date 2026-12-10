// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Memory/MemoryView.h"
#include "RHIShaderLibrary.h"

class FIoDispatcher;

// Detect chunk-backed shaders in the selected streaming cook; no runtime mode flag.
// Cooker and uncooked/editor processes keep their existing input.
bool IsSelectedDirectZenShaderLibraryInput();

// RenderCore-private ready-buffer decoder. HeaderBytes is borrowed for this call only.
FRHIShaderLibrary* CreateZenShaderCodeArchiveFromHeader(
	EShaderPlatform Platform, const FString& LibraryName, const FString& AddressLibraryName,
	FIoDispatcher& Dispatcher, FMemoryView HeaderBytes);

// Selected direct-Zen factory. It performs one header lookup/read and dispatches the ready bytes
// to either this decoder or the existing packed decoder.
FRHIShaderLibrary* CreateDirectZenShaderCodeArchive(
	EShaderPlatform Platform, const FString& LibraryName, FIoDispatcher& Dispatcher);
