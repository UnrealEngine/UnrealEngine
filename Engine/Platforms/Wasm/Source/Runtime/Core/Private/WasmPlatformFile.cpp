// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2, D9): the physical file layer on Wasm is Unix's POSIX implementation, compiled here:
// WasmFS provides open, pread, pwrite, fstat, mkdir, opendir and a copying mmap. Case-insensitive lookups are done by WasmFS's
// icase backend (WasmStartup.cpp), not by the Unix layer's mapper, so the Unix mapper stays off.

#include "WasmPlatformFile.h"

#define UNIX_PLATFORM_FILE_SPEEDUP_FILE_OPERATIONS 1
#include <time.h>
typedef time_t __time_t; // the Unix file uses glibc's name for time_t (musl has none)
#include "Unix/UnixPlatformFile.cpp"

// The Unix file layer's tunables (defined in UnixPlatformMemory.cpp on Unix): no exclusive locks (one process per page) and
// no file-mapping cache (WasmFS copies on mmap)
bool GAllowExclusiveLockOnWrite = false;
int32 CORE_API GMaxNumberFileMappingCache = 0;

IPlatformFile& IPlatformFile::GetPlatformPhysical()
{
	static FUnixPlatformFile Singleton;
	return Singleton;
}
