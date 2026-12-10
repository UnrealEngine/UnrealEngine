// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Dynamic loader for the zencompute-client library.
 *
 * Streaming workers must load zencompute-client dynamically rather than link
 * it: the library is planted next to the worker executable by the runner that
 * launches it, so the library always matches the runner it talks to. The wire
 * protocol is a private contract between the runner and the library it
 * supplied; the C API in zencomputeclient.h is the only stable surface and
 * evolves additively, so a newer library always runs a worker compiled
 * against an older ZCC_API_VERSION (see docs/specs/StreamingCompute.md §6).
 *
 * The reverse works too: a worker compiled against this header loads a
 * library that implements an older version. Every entry of version 1 is
 * required; an entry introduced later is resolved when the library exports
 * it and is NULL in the table otherwise, so the worker tests it before use:
 *
 *   if (Api.ActionWriteCompressedOutput != NULL) ... else ... (version 1 calls)
 *
 * A worker that cannot do without a later entry defines
 * ZCC_API_REQUIRED_VERSION to the version that introduced it before including
 * this header; ZccLoadApi then refuses an older library.
 *
 * This header is self-contained (platform loader API + zencomputeclient.h
 * only) so worker implementations outside the zen source tree can copy it
 * verbatim. Usage:
 *
 *   ZccApi Api;
 *   char   Error[256];
 *   if (!ZccLoadApi(MyExecutableDir, &Api, Error, sizeof Error))
 *   {
 *       fprintf(stderr, "%s\n", Error);
 *       return 1;
 *   }
 *   ZccConnection* Connection = NULL;
 *   if (Api.Connect(NULL, &Worker, &Connection) != ZCC_OK) ...
 *
 * Do NOT #define ZEN_COMPUTE_CLIENT_BUILD when using this header; the ZccApi
 * table replaces the import declarations entirely.
 */

#include "zencomputeclient.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <dlfcn.h>
#endif

/** The lowest library version ZccLoadApi accepts: every entry up to this
	version is non-NULL in a loaded table. */
#ifndef ZCC_API_REQUIRED_VERSION
#	define ZCC_API_REQUIRED_VERSION 1
#endif

#ifdef __cplusplus
extern "C"
{
#endif

	/** Function-pointer table over the complete Zcc C API, resolved from a
		dynamically loaded zencompute-client library. Field names match the
		exported symbols minus the "Zcc" prefix. An entry introduced after
		version ZCC_API_REQUIRED_VERSION is NULL when the loaded library does
		not have it. */
	typedef struct ZccApi
	{
		void* LibraryHandle; /**< HMODULE / dlopen handle; ZccUnloadApi frees it */

		uint32_t (*GetApiVersion)(void);
		const char* (*LastErrorMessage)(void);
		ZccResult (*Connect)(const char* EndpointUri, const ZccWorkerDesc* Worker, ZccConnection** OutConnection);
		void (*Disconnect)(ZccConnection* Connection);
		ZccResult (*WaitForAction)(ZccConnection* Connection, int32_t TimeoutMs, ZccAction** OutAction);
		uint64_t (*ActionId)(const ZccAction* Action);
		const char* (*ActionFunction)(const ZccAction* Action);
		ZccResult (*ActionParameters)(const ZccAction* Action, const void** OutData, uint64_t* OutSize);
		uint32_t (*ActionInputCount)(const ZccAction* Action);
		const char* (*ActionInputName)(const ZccAction* Action, uint32_t Index);
		uint64_t (*ActionInputSize)(const ZccAction* Action, uint32_t Index);
		ZccResult (*ActionInputHash)(const ZccAction* Action, uint32_t Index, ZccHash* OutHash);
		int32_t (*ActionIsCancelled)(const ZccAction* Action);
		ZccResult (*ActionOpenInput)(ZccAction* Action, uint32_t Index, ZccStream** OutStream);
		ZccResult (*ActionOpenOutput)(ZccAction* Action, const char* Name, ZccStream** OutStream);
		ZccResult (*StreamRead)(ZccStream* Stream, void* Buffer, uint64_t BufferSize, uint64_t* OutBytesRead);
		ZccResult (*StreamWrite)(ZccStream* Stream, const void* Data, uint64_t Size);
		ZccResult (*StreamClose)(ZccStream* Stream);
		ZccResult (*ActionComplete)(ZccAction* Action, int32_t ExitCode, const char* StatusMessage);
		void (*ActionRelease)(ZccAction* Action);
		ZccResult (*ActionMapInput)(ZccAction* Action, uint32_t Index, const void** OutData, uint64_t* OutSize);
		void (*ActionUnmapInput)(ZccAction* Action, uint32_t Index);
		ZccResult (*WaitForTraceRequest)(ZccConnection* Connection, uint32_t KnownSerial, int32_t TimeoutMs, ZccTraceRequest* OutRequest);
		ZccResult (*ReportTrace)(ZccConnection* Connection, int32_t State, const uint8_t* SessionGuid);

		/* Since version 2 */
		ZccResult (*ActionWriteCompressedOutput)(ZccAction* Action, const char* Name, const void* Data, uint64_t Size);
	} ZccApi;

	/** Platform-specific file name of the zencompute-client shared library.
		The runner's plant step and the worker's loader must agree on this, so
		it lives here and nowhere else. */
	static inline const char* ZccPlatformLibraryName(void)
	{
#if defined(_WIN32)
		return "zencompute-client.dll";
#elif defined(__APPLE__)
	return "libzencompute-client.dylib";
#else
	return "libzencompute-client.so";
#endif
	}

	static inline void* ZccDynamicResolve_(void* LibraryHandle, const char* SymbolName)
	{
#if defined(_WIN32)
		return (void*)GetProcAddress((HMODULE)LibraryHandle, SymbolName);
#else
	return dlsym(LibraryHandle, SymbolName);
#endif
	}

	/** Whether ZccLoadApi fails for a library that lacks an entry introduced
		in Version. */
	static inline int ZccEntryIsRequired_(unsigned Version)
	{
		return Version <= (unsigned)ZCC_API_REQUIRED_VERSION;
	}

	/** Unloads a library loaded by ZccLoadApi. Only call once every connection
		is disconnected, every action and stream handle has been
		completed/released/closed, and every thread that called into the
		library has returned from it. ZccDisconnect returning does not
		establish the last point on its own: a thread it woke may still be
		returning from its interrupted call (see ZccDisconnect), so join the
		worker threads first. */
	static inline void ZccUnloadApi(ZccApi* Api)
	{
		if (Api == NULL || Api->LibraryHandle == NULL)
		{
			return;
		}
#if defined(_WIN32)
		FreeLibrary((HMODULE)Api->LibraryHandle);
#else
	dlclose(Api->LibraryHandle);
#endif
		memset(Api, 0, sizeof *Api);
	}

	/** Loads <LibraryDir>/<platform library name> and resolves its entry
		points into *OutApi. The library must report at least
		ZCC_API_REQUIRED_VERSION from ZccGetApiVersion() and export every entry
		up to that version; a later entry it does not export is left NULL
		(see the top of this header). LibraryDir should be
		the absolute path of the directory containing the planted library
		(typically the worker executable's own directory); it must not end
		with a path separator. On Windows the path is interpreted as UTF-8.

		Returns 1 on success. Returns 0 on failure with a description in
		OutError (a caller-supplied buffer of ErrorSize bytes) and *OutApi
		zeroed; nothing stays loaded. */
	static inline int ZccLoadApi(const char* LibraryDir, ZccApi* OutApi, char* OutError, size_t ErrorSize)
	{
		char LibraryPath[2048];

		if (OutError == NULL)
		{
			ErrorSize = 0; /* snprintf(NULL, 0, ...) is well-defined and drops the message */
		}
		else if (ErrorSize > 0)
		{
			OutError[0] = '\0';
		}
		if (OutApi == NULL)
		{
			snprintf(OutError, ErrorSize, "ZccLoadApi: invalid argument");
			return 0;
		}

		memset(OutApi, 0, sizeof *OutApi);
		if (LibraryDir == NULL)
		{
			snprintf(OutError, ErrorSize, "ZccLoadApi: invalid argument");
			return 0;
		}
		snprintf(LibraryPath,
				 sizeof LibraryPath,
				 "%s%c%s",
				 LibraryDir,
#if defined(_WIN32)
				 '\\',
#else
			 '/',
#endif
				 ZccPlatformLibraryName());

#if defined(_WIN32)
		{
			wchar_t WidePath[2048];
			if (MultiByteToWideChar(CP_UTF8, 0, LibraryPath, -1, WidePath, (int)(sizeof WidePath / sizeof WidePath[0])) == 0)
			{
				snprintf(OutError, ErrorSize, "ZccLoadApi: path conversion failed for '%s'", LibraryPath);
				return 0;
			}
			OutApi->LibraryHandle = (void*)LoadLibraryW(WidePath);
		}
		if (OutApi->LibraryHandle == NULL)
		{
			snprintf(OutError, ErrorSize, "ZccLoadApi: unable to load '%s' (error %lu)", LibraryPath, (unsigned long)GetLastError());
			return 0;
		}
#else
	OutApi->LibraryHandle = dlopen(LibraryPath, RTLD_NOW | RTLD_LOCAL);
	if (OutApi->LibraryHandle == NULL)
	{
		const char* DlError = dlerror();
		snprintf(OutError, ErrorSize, "ZccLoadApi: unable to load '%s' (%s)", LibraryPath, DlError != NULL ? DlError : "unknown error");
		return 0;
	}
#endif

#define ZCC_RESOLVE_ENTRY_(Field, Type)                                                            \
	OutApi->Field = (Type)ZccDynamicResolve_(OutApi->LibraryHandle, "Zcc" #Field);                 \
	if (OutApi->Field == NULL)                                                                     \
	{                                                                                              \
		snprintf(OutError, ErrorSize, "ZccLoadApi: '%s' does not export Zcc" #Field, LibraryPath); \
		ZccUnloadApi(OutApi);                                                                      \
		return 0;                                                                                  \
	}

		ZCC_RESOLVE_ENTRY_(GetApiVersion, uint32_t (*)(void))
		ZCC_RESOLVE_ENTRY_(LastErrorMessage, const char* (*)(void))
		ZCC_RESOLVE_ENTRY_(Connect, ZccResult (*)(const char*, const ZccWorkerDesc*, ZccConnection**))
		ZCC_RESOLVE_ENTRY_(Disconnect, void (*)(ZccConnection*))
		ZCC_RESOLVE_ENTRY_(WaitForAction, ZccResult (*)(ZccConnection*, int32_t, ZccAction**))
		ZCC_RESOLVE_ENTRY_(ActionId, uint64_t (*)(const ZccAction*))
		ZCC_RESOLVE_ENTRY_(ActionFunction, const char* (*)(const ZccAction*))
		ZCC_RESOLVE_ENTRY_(ActionParameters, ZccResult (*)(const ZccAction*, const void**, uint64_t*))
		ZCC_RESOLVE_ENTRY_(ActionInputCount, uint32_t (*)(const ZccAction*))
		ZCC_RESOLVE_ENTRY_(ActionInputName, const char* (*)(const ZccAction*, uint32_t))
		ZCC_RESOLVE_ENTRY_(ActionInputSize, uint64_t (*)(const ZccAction*, uint32_t))
		ZCC_RESOLVE_ENTRY_(ActionInputHash, ZccResult (*)(const ZccAction*, uint32_t, ZccHash*))
		ZCC_RESOLVE_ENTRY_(ActionIsCancelled, int32_t (*)(const ZccAction*))
		ZCC_RESOLVE_ENTRY_(ActionOpenInput, ZccResult (*)(ZccAction*, uint32_t, ZccStream**))
		ZCC_RESOLVE_ENTRY_(ActionOpenOutput, ZccResult (*)(ZccAction*, const char*, ZccStream**))
		ZCC_RESOLVE_ENTRY_(StreamRead, ZccResult (*)(ZccStream*, void*, uint64_t, uint64_t*))
		ZCC_RESOLVE_ENTRY_(StreamWrite, ZccResult (*)(ZccStream*, const void*, uint64_t))
		ZCC_RESOLVE_ENTRY_(StreamClose, ZccResult (*)(ZccStream*))
		ZCC_RESOLVE_ENTRY_(ActionComplete, ZccResult (*)(ZccAction*, int32_t, const char*))
		ZCC_RESOLVE_ENTRY_(ActionRelease, void (*)(ZccAction*))
		ZCC_RESOLVE_ENTRY_(ActionMapInput, ZccResult (*)(ZccAction*, uint32_t, const void**, uint64_t*))
		ZCC_RESOLVE_ENTRY_(ActionUnmapInput, void (*)(ZccAction*, uint32_t))
		ZCC_RESOLVE_ENTRY_(WaitForTraceRequest, ZccResult (*)(ZccConnection*, uint32_t, int32_t, ZccTraceRequest*))
		ZCC_RESOLVE_ENTRY_(ReportTrace, ZccResult (*)(ZccConnection*, int32_t, const uint8_t*))

		// The C API evolves additively, so the only incompatible library is
		// one older than the version the worker requires (the environment
		// supplying the library is older than the worker can do with).
		if (OutApi->GetApiVersion() < ZCC_API_REQUIRED_VERSION)
		{
			snprintf(OutError,
					 ErrorSize,
					 "ZccLoadApi: '%s' implements API version %u but this worker requires at least %u",
					 LibraryPath,
					 OutApi->GetApiVersion(),
					 (unsigned)ZCC_API_REQUIRED_VERSION);
			ZccUnloadApi(OutApi);
			return 0;
		}

		// Entries introduced after version 1: required from the version the
		// worker asks for, otherwise taken when the library exports them
#define ZCC_RESOLVE_ENTRY_SINCE_(Version, Field, Type)                              \
	OutApi->Field = (Type)ZccDynamicResolve_(OutApi->LibraryHandle, "Zcc" #Field);  \
	if (OutApi->Field == NULL && ZccEntryIsRequired_(Version))                      \
	{                                                                               \
		snprintf(OutError,                                                          \
				 ErrorSize,                                                         \
				 "ZccLoadApi: '%s' does not export Zcc" #Field " (API version %u)", \
				 LibraryPath,                                                       \
				 (unsigned)(Version));                                              \
		ZccUnloadApi(OutApi);                                                       \
		return 0;                                                                   \
	}

		ZCC_RESOLVE_ENTRY_SINCE_(2, ActionWriteCompressedOutput, ZccResult (*)(ZccAction*, const char*, const void*, uint64_t))

#undef ZCC_RESOLVE_ENTRY_SINCE_
#undef ZCC_RESOLVE_ENTRY_

		return 1;
	}

#ifdef __cplusplus
}
#endif
