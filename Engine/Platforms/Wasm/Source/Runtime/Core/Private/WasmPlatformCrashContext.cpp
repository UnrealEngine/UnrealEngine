// Copyright Epic Games, Inc. All Rights Reserved.
// w161: no crash report files on Wasm (the harness reads the log through OPFS).

#include "WasmPlatformCrashContext.h"

void FGenericCrashContext::CleanupPlatformSpecificFiles()
{
}
