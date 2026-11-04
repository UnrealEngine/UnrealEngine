// Copyright Epic Games, Inc. All Rights Reserved.
// No crash report files on Wasm (the harness reads the log through OPFS).

#include "WasmPlatformCrashContext.h"

void FGenericCrashContext::CleanupPlatformSpecificFiles()
{
}
