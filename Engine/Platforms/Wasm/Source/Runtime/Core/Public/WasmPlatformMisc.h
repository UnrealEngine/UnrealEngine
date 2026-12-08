// Copyright Epic Games, Inc. All Rights Reserved.


/*=============================================================================================
	WasmMisc.h: Wasm platform misc functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformMisc.h"
#include "CoreTypes.h"
#include "WasmDebugLogging.h"
#include "WasmSystemIncludes.h"
#include <emscripten/emscripten.h>

#define UE_DEBUG_BREAK_IMPL() PLATFORM_BREAK()

#ifdef __EMSCRIPTEN_PTHREADS__
#include <emscripten/threading.h>
#endif

#ifdef __EMSCRIPTEN_PTHREADS__
// Set the following define to 1 to build UE4 with rendering on a separate thread enabled.
// Currently this requires falling back to proxying all WebGL commands to the main browser
// thread, so it likely reduces performance, so disabled by default. When this is *disabled*,
// the OffscreenCanvas API is used instead.

// XXX(kainino0x): Enabling this seems to cause UE to attempt to use multiple contexts
// (CONTEXT_Shared and CONTEXT_Rendering). In WebGL, this is not possible (no resource sharing).
#define WASM_ENABLE_RENDERER_THREAD PLATFORM_RHITHREAD_DEFAULT_BYPASS
										// 0 for renderer running in main thread (OFFSCREENCANVAS_SUPPORT)
										// 1 for renderer proxied to main thread (OFFSCREEN_FRAMEBUFFER)
#else
#define WASM_ENABLE_RENDERER_THREAD 0 // non-multi-threading builds
#endif

// If Tracing is not enabled, replace them with no-ops.
#ifndef __EMSCRIPTEN_TRACING__

#define emscripten_trace_close() ((void)0))
#define emscripten_trace_enter_context(ctx) ((void)0))
#define emscripten_trace_exit_context() ((void)0))
#define emscripten_trace_record_frame_end() ((void)0))
#define emscripten_trace_record_frame_start() ((void)0))
#define emscripten_trace_report_memory_layout() ((void)0))
#define emscripten_trace_report_off_heap_data() ((void)0))

#endif // __EMSCRIPTEN_TRACING__

/**
 * Wasm implementation of the misc OS functions
 */
struct CORE_API FWasmMisc : public FGenericPlatformMisc
{
	static void PlatformInit();
	static const TCHAR* GetPlatformFeaturesModuleName();
	static FString GetDefaultLocale();
	static EAppReturnType::Type MessageBoxExt( EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption );
	AUTORTFM_OPEN static void GetSecureRandomBytes(void* Dest, SIZE_T Size);

	inline static int32 GetMaxPathLength()
	{
		return WASM_MAX_PATH;
	}

	static bool GetUseVirtualJoysticks()
	{
		return false;
	}

	inline static void Prefetch(const void* Ptr)
	{
		// @todo Wasm: implement this
	}
	inline static void Prefetch(const void* Ptr, int32 Offset)
	{
		// @todo Wasm: implement this
	}
	inline static void PrefetchBlock(const void* Ptr)
	{
		Prefetch(Ptr);
	}

	inline static void PrefetchBlock(const void* Ptr, int32 NumBytes)
	{
		// Use compile-time PLATFORM_CACHE_LINE_SIZE to avoid having to load a value before issuing prefetch instructions
		for (int32 Line = 0, NumLines = (NumBytes + PLATFORM_CACHE_LINE_SIZE - 1) / PLATFORM_CACHE_LINE_SIZE; Line < NumLines; ++Line)
		{
			Prefetch(Ptr, Line * PLATFORM_CACHE_LINE_SIZE);
		}
	}

	inline static int32 NumberOfCores()
	{
#ifdef __EMSCRIPTEN_PTHREADS__
		return 4;
//		return emscripten_num_logical_cores();
#else
		return 1;
#endif
	}

#ifdef __EMSCRIPTEN_PTHREADS__
	static int32 NumberOfWorkerThreadsToSpawn()
	{
		// XXX EMSCRIPTEN THREAD LIMIT - Limit number of threads at runtime. Besides, PTHREAD_POOL_SIZE preallocate before init.
		// TODO: Remove this override function once Wasm threads consume much less memory.
		return 1;
	}
#endif

	static int32 NumberOfIOWorkerThreadsToSpawn()
	{
#ifdef __EMSCRIPTEN_PTHREADS__
		// XXX EMSCRIPTEN THREAD LIMIT - Limit number of threads at runtime. Besides, PTHREAD_POOL_SIZE preallocate before init.
		// TODO: Remove this override function once Wasm threads consume much less memory.
		return 1;
#else
		return 4;
#endif
	}

	static bool AllowThreadHeartBeat()
	{
		return false;
	}

	inline static void MemoryBarrier()
	{
#ifdef __EMSCRIPTEN_PTHREADS__
		emscripten_atomic_fence();
#endif
	}

	/** Return true if a debugger is present */
	inline static bool IsDebuggerPresent()
	{
		return true;
	}

	static bool UseRenderThread()
	{
#ifdef __EMSCRIPTEN_PTHREADS__
		return !!WASM_ENABLE_RENDERER_THREAD;
#else
		return false;
#endif
	}

	static bool AllowAudioThread()
	{
#ifdef __EMSCRIPTEN_PTHREADS__
		return true;
#else
		return false; // note to self: GenericPlatform is true -- meaning, used fake threads if multithreading is not supported...
#endif
	}

	static bool ShouldDisplayTouchInterfaceOnFakingTouchEvents()
	{
		return false;
	}

	static bool DesktopTouchScreen()
	{
		return true;
	}

	static bool FullscreenSameAsWindowedFullscreen()
	{
		return true;
	}

	static bool AllowLocalCaching()
	{
		return true;
	}

	static const TCHAR* GetNullRHIShaderFormat()
	{
		return TEXT("SF_WEBGPU_MOBILE");
	}

	static void LocalPrint(const TCHAR* Str);
};

typedef FWasmMisc FPlatformMisc;
