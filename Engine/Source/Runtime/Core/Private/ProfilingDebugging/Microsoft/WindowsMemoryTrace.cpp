// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProfilingDebugging/MemoryTrace.h"

#include "ProfilingDebugging/TraceMalloc.h"

#if UE_MEMORY_TRACE_ENABLED

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "HAL/LLM/LLMPrivate.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/LowLevelMemTrackerUMR.h"
#include "HAL/MallocMimalloc.h"
#include "HAL/MemoryBase.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CString.h"
#include "Trace/Trace.inl"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include <winternl.h>
#include <intrin.h>
#include <malloc.h>

#if MIMALLOC_ENABLED
#include "Thirdparty/IncludeMiMalloc.h"
#endif //MIMALLOC_ENABLED


#if defined(PLATFORM_SUPPORTS_TRACE_WIN32_VIRTUAL_MEMORY_HOOKS)
#include <detours/detours.h>
#endif

#if (NTDDI_VERSION >= NTDDI_WIN10_RS4)
#pragma comment(lib, "mincore.lib") // VirtualAlloc2
#endif

////////////////////////////////////////////////////////////////////////////////
FMalloc* MemoryTrace_CreateInternal(FMalloc*, int32, const WIDECHAR* const*);

////////////////////////////////////////////////////////////////////////////////
struct FAddrPack
{
			FAddrPack() = default;
			FAddrPack(UPTRINT Addr, uint16 Value) { Set(Addr, Value); }
	void	Set(UPTRINT Addr, uint16 Value) { Inner = uint64(Addr) | (uint64(Value) << 48ull); }
	uint64	Inner;
};
static_assert(sizeof(FAddrPack) == sizeof(uint64), "");

////////////////////////////////////////////////////////////////////////////////
#if defined(PLATFORM_SUPPORTS_TRACE_WIN32_VIRTUAL_MEMORY_HOOKS)

class FVirtualWinApiHooks
{
public:
	static void				Initialize(const bool bInHookForLLMReport);

private:
							FVirtualWinApiHooks();
	static LPVOID WINAPI	VmAlloc(LPVOID Address, SIZE_T Size, DWORD Type, DWORD Protect);
	static LPVOID WINAPI	VmAllocEx(HANDLE Process, LPVOID Address, SIZE_T Size, DWORD Type, DWORD Protect);
#if (NTDDI_VERSION >= NTDDI_WIN10_RS4)
	static PVOID WINAPI		VmAlloc2(HANDLE Process, PVOID BaseAddress, SIZE_T Size, ULONG AllocationType,
								ULONG PageProtection, MEM_EXTENDED_PARAMETER* ExtendedParameters, ULONG ParameterCount);
	static PVOID(WINAPI* VmAlloc2Orig)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
	typedef PVOID(__stdcall* FnVirtualAlloc2)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
#else
	static LPVOID WINAPI	VmAlloc2(HANDLE Process, LPVOID BaseAddress, SIZE_T Size, ULONG AllocationType,
								ULONG PageProtection, void* ExtendedParameters, ULONG ParameterCount);
	static LPVOID(WINAPI* VmAlloc2Orig)(HANDLE, LPVOID, SIZE_T, ULONG, ULONG, /*MEM_EXTENDED_PARAMETER* */ void*, ULONG);
	typedef LPVOID(__stdcall* FnVirtualAlloc2)(HANDLE, LPVOID, SIZE_T, ULONG, ULONG, /* MEM_EXTENDED_PARAMETER* */ void*, ULONG);
#endif
	static BOOL WINAPI		VmFree(LPVOID Address, SIZE_T Size, DWORD Type);
	static BOOL WINAPI		VmFreeEx(HANDLE Process, LPVOID Address, SIZE_T Size, DWORD Type);
	static LPVOID			(WINAPI *VmAllocOrig)(LPVOID, SIZE_T, DWORD, DWORD);
	static LPVOID			(WINAPI *VmAllocExOrig)(HANDLE, LPVOID, SIZE_T, DWORD, DWORD);
	static BOOL				(WINAPI *VmFreeOrig)(LPVOID, SIZE_T, DWORD);
	static BOOL				(WINAPI *VmFreeExOrig)(HANDLE, LPVOID, SIZE_T, DWORD);

#if defined(LLM_UMR_ENABLED)
	static void* (__cdecl* MallocOrig)(size_t);
	static void* __cdecl Malloc(size_t);
	static void* (__cdecl* ReallocOrig)(void*, size_t);
	static void* __cdecl Realloc(void*, size_t);
	static void* (__cdecl* CallocOrig)(size_t, size_t);
	static void* __cdecl Calloc(size_t, size_t);
	static void (__cdecl* FreeOrig)(void*);
	static void __cdecl Free(void*);

	static void* (__cdecl* _mm_mallocOrig)(size_t, size_t);
	static void* __cdecl MMMalloc(size_t, size_t);
	static void* (__cdecl* _mm_reallocOrig)(void*, size_t, size_t);
	static void* __cdecl MMRealloc(void*, size_t, size_t);
	static void (__cdecl* _mm_freeOrig)(void*);
	static void __cdecl MMFree(void*);

#if MIMALLOC_ENABLED
	// MiMalloc
	static void* (__cdecl* mi_mallocAlignedOrig)(size_t, size_t);
	static void* __cdecl MiMallocAligned(size_t, size_t);
	static void* (__cdecl* mi_zallocAlignedOrig)(size_t, size_t);
	static void* __cdecl MiZallocAligned(size_t, size_t);
	static void* (__cdecl* mi_reallocAlignedOrig)(void*, size_t, size_t);
	static void* __cdecl MiReallocAligned(void*, size_t, size_t);
	static void* (__cdecl* mi_reallocOrig)(void*, size_t);
	static void* __cdecl MiRealloc(void*, size_t);
	static void (__cdecl* mi_freeOrig)(void*);
	static void __cdecl MiFree(void*);
#endif //MIMALLOC_ENABLED
#endif //LLM_UMR_ENABLED
};

////////////////////////////////////////////////////////////////////////////////
LPVOID	(WINAPI *FVirtualWinApiHooks::VmAllocOrig)(LPVOID, SIZE_T, DWORD, DWORD);
LPVOID	(WINAPI *FVirtualWinApiHooks::VmAllocExOrig)(HANDLE, LPVOID, SIZE_T, DWORD, DWORD);
#if (NTDDI_VERSION >= NTDDI_WIN10_RS4)
PVOID	(WINAPI* FVirtualWinApiHooks::VmAlloc2Orig)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
#else
LPVOID	(WINAPI* FVirtualWinApiHooks::VmAlloc2Orig)(HANDLE, LPVOID, SIZE_T, ULONG, ULONG, /*MEM_EXTENDED_PARAMETER* */ void*, ULONG);
#endif
BOOL	(WINAPI *FVirtualWinApiHooks::VmFreeOrig)(LPVOID, SIZE_T, DWORD);
BOOL	(WINAPI *FVirtualWinApiHooks::VmFreeExOrig)(HANDLE, LPVOID, SIZE_T, DWORD);

#if defined(LLM_UMR_ENABLED)
void* (__cdecl* FVirtualWinApiHooks::MallocOrig)(size_t);
void* (__cdecl* FVirtualWinApiHooks::ReallocOrig)(void*, size_t);
void* (__cdecl* FVirtualWinApiHooks::CallocOrig)(size_t, size_t);
void (__cdecl* FVirtualWinApiHooks::FreeOrig)(void*);

void* (__cdecl* FVirtualWinApiHooks::_mm_mallocOrig)(size_t, size_t);
void* (__cdecl* FVirtualWinApiHooks::_mm_reallocOrig)(void*, size_t, size_t);
void (__cdecl* FVirtualWinApiHooks::_mm_freeOrig)(void*);

#if MIMALLOC_ENABLED
void* (__cdecl* FVirtualWinApiHooks::mi_mallocAlignedOrig)(size_t, size_t);
void* (__cdecl* FVirtualWinApiHooks::mi_zallocAlignedOrig)(size_t, size_t);
void* (__cdecl* FVirtualWinApiHooks::mi_reallocAlignedOrig)(void*, size_t, size_t);
void* (__cdecl* FVirtualWinApiHooks::mi_reallocOrig)(void*, size_t);
void (__cdecl* FVirtualWinApiHooks::mi_freeOrig)(void*);
#endif // MIMALLOC_ENABLED
#endif //LLM_UMR_ENABLED

////////////////////////////////////////////////////////////////////////////////
void FVirtualWinApiHooks::Initialize(const bool bInHookForLLMReport)
{
	// Note that hooking alloc functions is done last as applying the hook can
	// allocate some memory pages.

	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());

	VmFreeOrig = VirtualFree;
	DetourAttach(&VmFreeOrig, &FVirtualWinApiHooks::VmFree);

	VmFreeExOrig = VirtualFreeEx;
	DetourAttach(&VmFreeExOrig, &FVirtualWinApiHooks::VmFreeEx);

#if defined(LLM_UMR_ENABLED)
	if (bInHookForLLMReport)
	{
		FreeOrig = ::free;
		DetourAttach(&FreeOrig, &FVirtualWinApiHooks::Free);

		_mm_freeOrig = ::_aligned_free;
		DetourAttach(&_mm_freeOrig, &FVirtualWinApiHooks::MMFree);

		MallocOrig = ::malloc;
		DetourAttach(&MallocOrig, &FVirtualWinApiHooks::Malloc);

		ReallocOrig = ::realloc;
		DetourAttach(&ReallocOrig, &FVirtualWinApiHooks::Realloc);

		CallocOrig = ::calloc;
		DetourAttach(&CallocOrig, &FVirtualWinApiHooks::Calloc);

		_mm_mallocOrig = ::_aligned_malloc;
		DetourAttach(&_mm_mallocOrig, &FVirtualWinApiHooks::MMMalloc);

		_mm_reallocOrig = ::_aligned_realloc;
		DetourAttach(&_mm_reallocOrig, &FVirtualWinApiHooks::MMRealloc);

#if MIMALLOC_ENABLED
		mi_mallocAlignedOrig = mi_malloc_aligned;
		DetourAttach(&mi_mallocAlignedOrig, &FVirtualWinApiHooks::MiMallocAligned);
		
		mi_zallocAlignedOrig = mi_zalloc_aligned;
		DetourAttach(&mi_zallocAlignedOrig, &FVirtualWinApiHooks::MiZallocAligned);

		mi_reallocAlignedOrig = mi_realloc_aligned;
		DetourAttach(&mi_reallocAlignedOrig, &FVirtualWinApiHooks::MiReallocAligned);

		mi_reallocOrig = mi_realloc;
		DetourAttach(&mi_reallocOrig, &FVirtualWinApiHooks::MiRealloc);

		mi_freeOrig = mi_free;
		DetourAttach(&mi_freeOrig, &FVirtualWinApiHooks::MiFree);
#endif //MIMALLOC_ENABLED
	}
#endif // LLM_UMR_ENABLED

#if PLATFORM_WINDOWS
#if (NTDDI_VERSION >= NTDDI_WIN10_RS4)
	{
		VmAlloc2Orig = VirtualAlloc2;
		DetourAttach(&VmAlloc2Orig, &FVirtualWinApiHooks::VmAlloc2);
	}
#else // NTDDI_VERSION
	{
		VmAlloc2Orig = nullptr;
		HINSTANCE DllInstance;
		DllInstance = LoadLibrary(TEXT("kernelbase.dll"));
		if (DllInstance != NULL)
		{
PRAGMA_DISABLE_CAST_FUNCTION_TYPE_MISMATCH_WARNINGS
			VmAlloc2Orig = (FnVirtualAlloc2)GetProcAddress(DllInstance, "VirtualAlloc2");
PRAGMA_ENABLE_CAST_FUNCTION_TYPE_MISMATCH_WARNINGS
			FreeLibrary(DllInstance);
		}
		if (VmAlloc2Orig)
		{
			DetourAttach(&VmAlloc2Orig, &FVirtualWinApiHooks::VmAlloc2);
		}
	}
#endif // NTDDI_VERSION
#endif // PLATFORM_WINDOWS

	VmAllocExOrig = VirtualAllocEx;
	DetourAttach(&VmAllocExOrig, &FVirtualWinApiHooks::VmAllocEx);

	VmAllocOrig = VirtualAlloc;
	DetourAttach(&VmAllocOrig, &FVirtualWinApiHooks::VmAlloc);

	LONG Result = DetourTransactionCommit();
	if (Result != NO_ERROR)
	{
		UE_LOGF(LogMemory, Warning, "Memory trace failed to install hooks. Detours returned 0x%08x", Result);
	}
}

#if defined(LLM_UMR_ENABLED)

void FVirtualWinApiHooks::Free(void* InPtr)
{
	LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	FreeOrig(InPtr);
}

void* FVirtualWinApiHooks::Malloc(size_t InSize)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* Ptr = MallocOrig(InSize);
	LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ptr);
	return Ptr;
}

void* FVirtualWinApiHooks::Realloc(void* InPtr, size_t InSize)
{
	// NOTE: This is the new requested size regardless of realloc outcome below
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* NewPtr = ReallocOrig(InPtr, InSize);
	if (NewPtr != nullptr)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, NewPtr);
	}
	else if (InSize == 0)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	}
	return NewPtr;
}

void* FVirtualWinApiHooks::Calloc(size_t InNum, size_t InSize)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InNum * InSize);
	void* Ptr = CallocOrig(InNum, InSize);
	LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ptr);
	return Ptr;
}

void* FVirtualWinApiHooks::MMMalloc(size_t InSize, size_t InAlign)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* Ptr = _mm_mallocOrig(InSize, InAlign);
	LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ptr);
	return Ptr;
}

void* FVirtualWinApiHooks::MMRealloc(void *InPtr, size_t InSize, size_t InAlign)
{
	// NOTE: This is the new requested size regardless of realloc outcome below
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* NewPtr = _mm_reallocOrig(InPtr, InSize, InAlign);
	if (NewPtr != nullptr)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, NewPtr);
	}
	else if (InSize == 0)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	}
	return NewPtr;
}

void FVirtualWinApiHooks::MMFree(void *InPtr)
{
	LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	_mm_freeOrig(InPtr);
}

#if MIMALLOC_ENABLED
void* FVirtualWinApiHooks::MiMallocAligned(size_t InSize, size_t InAlign)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* Ptr = mi_mallocAlignedOrig(InSize, InAlign);
	LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ptr);

	return Ptr;
}

void* FVirtualWinApiHooks::MiZallocAligned(size_t InSize, size_t InAlign)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InSize);
	void* Ptr = mi_zallocAlignedOrig(InSize, InAlign);
	LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ptr);

	return Ptr;
}

void* FVirtualWinApiHooks::MiReallocAligned(void* InPtr, size_t InNewSize, size_t InNewAlign)
{
	// NOTE: This is the new requested size regardless of realloc outcome below
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InNewSize);
	void* NewPtr = mi_reallocAlignedOrig(InPtr, InNewSize, InNewAlign);
	if (NewPtr != nullptr)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, NewPtr);
	}
	else if (InNewSize == 0)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	}
	return NewPtr;
}

void* FVirtualWinApiHooks::MiRealloc(void* InPtr, size_t InNewSize)
{
	// NOTE: This is the new requested size regardless of realloc outcome below
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, InNewSize);
	void* NewPtr = mi_reallocOrig(InPtr, InNewSize);
	if (NewPtr != nullptr)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, NewPtr);
	}
	else if (InNewSize == 0)
	{
		LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	}
	return NewPtr;
}

void FVirtualWinApiHooks::MiFree(void* InPtr)
{
	LLM_UMR_MEMORY_TRACK_FREE(InPtr);
	mi_freeOrig(InPtr);
}
#endif //MIMALLOC_ENABLED
#endif //LLM_UMR_ENABLED

////////////////////////////////////////////////////////////////////////////////
LPVOID WINAPI FVirtualWinApiHooks::VmAlloc(LPVOID Address, SIZE_T Size, DWORD Type, DWORD Protect)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, Size);
	LPVOID Ret = VmAllocOrig(Address, Size, Type, Protect);

	// Track any reserve for now. Going forward we need events to differentiate reserves/commits and
	// corresponding information on frees.
	if (Ret != nullptr &&
		((Type & MEM_RESERVE) || ((Type & MEM_COMMIT) && Address == nullptr)))
	{
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, (void*)Ret);
		MemoryTrace_Alloc((uint64)Ret, Size, 0, EMemoryTraceRootHeap::SystemMemory);
		MemoryTrace_MarkAllocAsHeap((uint64)Ret, EMemoryTraceRootHeap::SystemMemory);
	}

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
BOOL WINAPI FVirtualWinApiHooks::VmFree(LPVOID Address, SIZE_T Size, DWORD Type)
{
	if (Type & MEM_RELEASE)
	{
		LLM_UMR_MEMORY_TRACK_FREE(Address);
		MemoryTrace_UnmarkAllocAsHeap((uint64)Address, EMemoryTraceRootHeap::SystemMemory);
		MemoryTrace_Free((uint64)Address, EMemoryTraceRootHeap::SystemMemory);
	}

	return VmFreeOrig(Address, Size, Type);
}

////////////////////////////////////////////////////////////////////////////////
LPVOID WINAPI FVirtualWinApiHooks::VmAllocEx(HANDLE Process, LPVOID Address, SIZE_T Size, DWORD Type, DWORD Protect)
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, Size);
	LPVOID Ret = VmAllocExOrig(Process, Address, Size, Type, Protect);

	if (Process == GetCurrentProcess() && Ret != nullptr &&
		((Type & MEM_RESERVE) || ((Type & MEM_COMMIT) && Address == nullptr)))
	{
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ret);
		MemoryTrace_Alloc((uint64)Ret, Size, 0, EMemoryTraceRootHeap::SystemMemory);
		MemoryTrace_MarkAllocAsHeap((uint64)Ret, EMemoryTraceRootHeap::SystemMemory);
	}

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
BOOL WINAPI FVirtualWinApiHooks::VmFreeEx(HANDLE Process, LPVOID Address, SIZE_T Size, DWORD Type)
{
	if (Process == GetCurrentProcess() && (Type & MEM_RELEASE))
	{
		LLM_UMR_MEMORY_TRACK_FREE(Address);
		MemoryTrace_UnmarkAllocAsHeap((uint64)Address, EMemoryTraceRootHeap::SystemMemory);
		MemoryTrace_Free((uint64)Address, EMemoryTraceRootHeap::SystemMemory);
	}

	return VmFreeExOrig(Process, Address, Size, Type);
}

////////////////////////////////////////////////////////////////////////////////
#if (NTDDI_VERSION >= NTDDI_WIN10_RS4)
PVOID WINAPI FVirtualWinApiHooks::VmAlloc2(HANDLE Process, PVOID BaseAddress, SIZE_T Size, ULONG Type,
	ULONG PageProtection, MEM_EXTENDED_PARAMETER* ExtendedParameters, ULONG ParameterCount)
#else
LPVOID WINAPI FVirtualWinApiHooks::VmAlloc2(HANDLE Process, LPVOID BaseAddress, SIZE_T Size, ULONG Type,
	ULONG PageProtection, /*MEM_EXTENDED_PARAMETER* */ void* ExtendedParameters, ULONG ParameterCount)
#endif
{
	LLM_UMR_SCOPED_REPORT_ALLOC(UMRScope, Size);
	LPVOID Ret = VmAlloc2Orig(Process, BaseAddress, Size, Type, PageProtection, ExtendedParameters, ParameterCount);

	if (Process == GetCurrentProcess() && Ret != nullptr &&
		((Type & MEM_RESERVE) || ((Type & MEM_COMMIT) && BaseAddress == nullptr)))
	{
		LLM_UMR_MEMORY_TRACK_ALLOC(UMRScope, Ret);
		MemoryTrace_Alloc((uint64)Ret, Size, 0, EMemoryTraceRootHeap::SystemMemory);
		MemoryTrace_MarkAllocAsHeap((uint64)Ret, EMemoryTraceRootHeap::SystemMemory);
	}

	return Ret;
}
#endif // defined(PLATFORM_SUPPORTS_TRACE_WIN32_VIRTUAL_MEMORY_HOOKS)

////////////////////////////////////////////////////////////////////////////////
FMalloc* MemoryTrace_Create(FMalloc* InMalloc)
{
	bool bEnabled = false;

	int ArgC = 0;
	const WIDECHAR* CmdLine = ::GetCommandLineW();
	const WIDECHAR* const* ArgV = ::CommandLineToArgvW(CmdLine, &ArgC);
	FMalloc* OutMalloc = MemoryTrace_CreateInternal(InMalloc, ArgC, ArgV);
	::LocalFree(HLOCAL(ArgV));

	if (OutMalloc != InMalloc)
	{
#if defined(PLATFORM_SUPPORTS_TRACE_WIN32_VIRTUAL_MEMORY_HOOKS)
		// Check for LLM untracked command line options as we need to trampoline memory funcs early.
		bool bHookForLLMUntrackedReport = false;
		
#if defined(LLM_UMR_ENABLED)
		uint64 FilterSizeInBytes = 0ull;
		if (UE::LLMPrivate::FLLMGlobals::DoesCommandLineEnableLLM(CmdLine) &&
			UE::LLMPrivate::FLLMGlobals::DoesCommandLineEnableUntrackedMemoryReport(CmdLine, &FilterSizeInBytes))
		{
			bHookForLLMUntrackedReport = FilterSizeInBytes > 0ull;
		}
#endif //LLM_UMR_ENABLED

		FVirtualWinApiHooks::Initialize(bHookForLLMUntrackedReport);
#endif //PLATFORM_SUPPORTS_TRACE_WIN32_VIRTUAL_MEMORY_HOOKS
	}

	return OutMalloc;
}

#include "Windows/HideWindowsPlatformTypes.h"

#endif // UE_MEMORY_TRACE_ENABLED
