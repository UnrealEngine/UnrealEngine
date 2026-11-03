// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2): misc OS functions on Wasm, mostly the generic ones.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "WasmSystemIncludes.h"

#define UE_DEBUG_BREAK_IMPL() PLATFORM_BREAK()

struct FWasmPlatformMisc : public FGenericPlatformMisc
{
	static CORE_API void PlatformPreInit();
	static CORE_API void PlatformInit();
	static CORE_API int32 NumberOfCores();
	static CORE_API int32 NumberOfCoresIncludingHyperthreads();
	static CORE_API int32 NumberOfWorkerThreadsToSpawn();
	static CORE_API const TCHAR* GetDefaultDeviceProfileName();
	static CORE_API void LocalPrint(const TCHAR* Str);
	static CORE_API void LowLevelOutputDebugString(const TCHAR* Message);
	static CORE_API void RequestExit(bool Force, const TCHAR* CallSite = nullptr);
	static CORE_API void RequestExitWithStatus(bool Force, uint8 ReturnCode, const TCHAR* CallSite = nullptr);
	static CORE_API bool HasOverriddenReturnCode(uint8* OverriddenReturnCodeToUsePtr);
	static CORE_API FString GetOSVersion();
	static CORE_API FString GetCPUBrand();
	static CORE_API FString GetCPUVendor();
	static CORE_API int32 GetMaxPathLength();
	static CORE_API const TCHAR* GetNullRHIShaderFormat();
	static CORE_API void CreateGuid(struct FGuid& Result);

	/** No debugger to break into: ensures log and continue (the generic answer, true, turns each ensure into a trap) */
	FORCEINLINE static bool IsDebuggerPresent()
	{
		return false;
	}

	UE_FORCEINLINE_HINT static void MemoryBarrier()
	{
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
	}

	// WebAssembly has no prefetch instruction. The generic versions crash on purpose (they write to address 3, which in
	// wasm silently corrupts the bottom of the main stack), so all three are replaced.
	FORCEINLINE static void Prefetch(const void* Ptr)
	{
	}

	FORCEINLINE static void Prefetch(const void* Ptr, int32 Offset)
	{
	}

	FORCEINLINE static void PrefetchBlock(const void* Ptr, int32 NumBytes)
	{
	}
};

typedef FWasmPlatformMisc FPlatformMisc;
