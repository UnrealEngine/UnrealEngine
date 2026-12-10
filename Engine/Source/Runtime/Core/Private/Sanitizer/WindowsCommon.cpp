// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sanitizer/WindowsCommon.h"

#include "Misc/CoreMiscDefines.h"

#if PLATFORM_WINDOWS && USING_INSTRUMENTATION

#include "Sanitizer/SanitizerCommon.h"

#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Instrumentation/Defines.h"

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"

namespace UE::Sanitizer::WindowsCommon
{
	using UE::Sanitizer::CommonBase::bIsResettingShadow;
	using UE::Sanitizer::CommonBase::ResettingShadowThreadId;

	UPTRINT ShadowBase = 0;
	UPTRINT ShadowSize = 0;
	UPTRINT ShadowClockBase = 0;
	UPTRINT ShadowEnd = 0;
	UPTRINT ShadowBitmapBase = 0;
	UPTRINT ShadowBitmapSize = 0;
	UPTRINT ShadowBitmapEnd = 0;
	UPTRINT DirtyShadowBitmapBase = 0;
	UPTRINT DirtyShadowBitmapSize = 0;
	UPTRINT DirtyShadowBitmapEnd = 0;
	UPTRINT PageSize = 0;
	UPTRINT PageSizeBitShift = 0;
	UPTRINT PageSizeMask = 0;
	volatile bool bHasShadowMemoryMapped = false;

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool HasShadowMemoryMapped()
	{
		return bHasShadowMemoryMapped;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void SleepMS(uint32 MilliSeconds)
	{
		Sleep(MilliSeconds);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void PrepareTrampoline(void* ThunkFunctionAddress, void* DestFunctionAddress, bool bUseRETBypass)
	{
		UPTRINT ThunkFunctionStart = (UPTRINT)ThunkFunctionAddress;

		uint8* PrefixStart = (uint8*)(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS);
		for (int32 Index = 0; Index < INSTRUMENTATION_HOTPATCH_PREFIX_NOPS; ++Index)
		{
			// Verify that we have NOPs to store the trampoline.
			if (PrefixStart[Index] != 0x90)
			{

				UE_LOGF(LogSanitizerCommon, Fatal, "The function at address %p doesn't have a patchable prefix or was already patched by another system", ThunkFunctionAddress);
				return;
			}
		}

		uint16* FunctionStart = (uint16*)(ThunkFunctionStart);
		if (*FunctionStart != 0xC3C3 /* RETs */ && *FunctionStart != 0x9066 /* Two byte NOP */)
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "The function at address %p doesn't have a patchable entry or was already patched by another system", ThunkFunctionAddress);
			return;
		}

		unsigned long OldProtection;
		if (!VirtualProtect(reinterpret_cast<void*>(PrefixStart), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, PAGE_EXECUTE_READWRITE, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to change page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}

		// Set up the unconditional absolute jump
		uint8* Trampoline = (uint8*)(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS);
		*(uint16*)(Trampoline + 0)  = 0xB848; /* MOV RAX, imm64  */
		*(uint64*)(Trampoline + 2)  = (uint64)DestFunctionAddress;
		*(uint16*)(Trampoline + 10) = 0xE0FF; /* JMP RAX */

		/* Replace NOP by RETs to further improve perf when instructed to do so */
		if (bUseRETBypass)
		{
			*(uint16*)ThunkFunctionStart = 0xC3C3;
		}

		// Restore old protection
		if (!VirtualProtect(reinterpret_cast<void*>(PrefixStart), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, OldProtection, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to restore page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void CleanupTrampoline(void* ThunkFunctionAddress)
	{
		UPTRINT ThunkFunctionStart = (UPTRINT)ThunkFunctionAddress;

		uint8* PrefixStart = (uint8*)(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS);

		unsigned long OldProtection;
		if (!VirtualProtect(PrefixStart, INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, PAGE_EXECUTE_READWRITE, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to change page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}

		// Make sure there is no jmp left, equivalent to deactivation.
		// This is actually atomic and won't cause any crashes during the transition.
		*(uint16*)ThunkFunctionStart = 0x9066; /* Replace by 2-byte NOP */

		// Restore all the NOPs that were overwritten
		memset(PrefixStart, 0x90, INSTRUMENTATION_HOTPATCH_PREFIX_NOPS);

		// Restore old protection
		if (!VirtualProtect(PrefixStart, INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, OldProtection, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to restore page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void ActivateTrampoline(void* ThunkFunctionAddress)
	{
		UPTRINT ThunkFunctionStart = (UPTRINT)ThunkFunctionAddress;

		unsigned long OldProtection;
		if (!VirtualProtect(reinterpret_cast<void*>(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, PAGE_EXECUTE_READWRITE, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to change page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}

		// Set up a relative jump to the beginning of the prefix section
		// This is actually atomic and won't cause any crashes during the transition.
		uint16 JmpRelativeOperand = 0xFE - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS;
		*(uint16*)ThunkFunctionStart = (uint16)(JmpRelativeOperand << 8) | 0xEB; /* JMP -INSTRUMENTATION_HOTPATCH_PREFIX_NOPS */

		// Restore old protection
		if (!VirtualProtect(reinterpret_cast<void*>(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, OldProtection, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to restore page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void DeactivateTrampoline(void* ThunkFunctionAddress, bool bUseRETBypass)
	{
		UPTRINT ThunkFunctionStart = (UPTRINT)ThunkFunctionAddress;

		unsigned long OldProtection;
		if (!VirtualProtect(reinterpret_cast<void*>(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, PAGE_EXECUTE_READWRITE, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to change page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}

		/* Replace NOP by RETs to further improve perf when instructed to do so */
		if (bUseRETBypass)
		{
			*(uint16*)ThunkFunctionStart = 0xC3C3;
		}
		else
		{
			// This is actually atomic and won't cause any crashes during the transition.
			*(uint16*)ThunkFunctionStart = 0x9066; /* Replace by 2-byte NOP */
		}

		// Restore old protection
		if (!VirtualProtect(reinterpret_cast<void*>(ThunkFunctionStart - INSTRUMENTATION_HOTPATCH_PREFIX_NOPS), INSTRUMENTATION_HOTPATCH_TOTAL_NOPS, OldProtection, &OldProtection))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Unable to restore page protection for hotpatching at %p (error %d)", ThunkFunctionAddress, GetLastError());
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void HideFirstChanceExceptionInVisualStudio()
	{
		// Tell MSVC to avoid flooding the debug output with first chance exception
		// since we're going to use an exception handler to commit shadow memory
		// on demand.
		__try
		{
			RaiseException(0x0E0736170, 0, 0, 0);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
			CA_SUPPRESS(6322)
		{
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void FlushInstructionCache()
	{
		::FlushInstructionCache(GetCurrentProcess(), 0, 0);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES uint32 GetCurrentThreadId()
	{
		return ::GetCurrentThreadId();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool HasThreadLocalStorage()
	{
		// TEB::ThreadLocalStoragePointer, which LdrpFreeTls clears during LdrShutdownThread.
		return __readgsqword(0x58) != 0;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void* GetTlsValue(uint32 Index)
	{
		return ::TlsGetValue(Index);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void SetTlsValue(uint32 Index, void* Value)
	{
		::TlsSetValue(Index, Value);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES uint32 AllocTlsSlot()
	{
		return ::TlsAlloc();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void FreeTlsSlot(uint32 Index)
	{
		::TlsFree(Index);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void AsymmetricThreadFenceHeavy()
	{
		// The function generates an interprocessor interrupt (IPI) to all processors that are part of the current process affinity.
		// It guarantees the visibility of write operations performed on one processor to the other processors.
		FlushProcessWriteBuffers();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool IsDebuggerPresent()
	{
		return ::IsDebuggerPresent();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void GetCurrentThreadStackLimits(void** LowLimit, void** HighLimit)
	{
		::GetCurrentThreadStackLimits(reinterpret_cast<PULONG_PTR>(LowLimit), reinterpret_cast<PULONG_PTR>(HighLimit));
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool IsThreadAlive(uint32 ThreadId)
	{
		HANDLE ThreadHandle = ::OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, ThreadId);
		if (ThreadHandle != NULL)
		{
			DWORD ExitCode = 0;
			BOOL bResult = ::GetExitCodeThread(ThreadHandle, &ExitCode);
			::CloseHandle(ThreadHandle);
			return bResult && ExitCode == STILL_ACTIVE;
		}

		return false;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void InitShadowMemory()
	{
		SYSTEM_INFO si;
		GetSystemInfo(&si);

		// -----------
		// Low Application Address Space
		// -----------
		// Shadow
		// -----------
		// High Application Address Space
		// -----------
		UPTRINT TotalAddressSpace = (UPTRINT)si.lpMaximumApplicationAddress - (UPTRINT)si.lpMinimumApplicationAddress;

		// We need 64 bytes of shadow for each 8 bytes of real application data. 8:1
		// We need a pointer to a clock bank (8 bytes) for each 8 bytes of application data 1:1
		// Reserve 9/10 of the space for the shadow so that we leave the application with 1/10 of the total address space
		InitShadowMemory(9 * (TotalAddressSpace / 10));

		// The 8:1 space so that we can compute the clock bank base address
		UPTRINT ShadowAccessSize = Align(8 * (TotalAddressSpace / 10), (UPTRINT)si.dwPageSize);
		ShadowClockBase = ShadowBase + ShadowAccessSize;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void InitShadowMemory(UPTRINT InShadowSize)
	{
		SYSTEM_INFO si;
		GetSystemInfo(&si);

		PageSize = si.dwPageSize;
		PageSizeBitShift = FPlatformMath::CeilLogTwo(PageSize);
		PageSizeMask = ~((1 << PageSizeBitShift) - 1);

		ShadowSize = Align(InShadowSize, PageSize);

		// Because page faults are super slow when attached with a debugger
		// we're going to use a bitmap view where each 4KB page of the shadow bitmap
		// is a bit. When that bit is 1, the page has already been committed so we
		// don't need to call VirtualAlloc for that page.
		// The required memory for this scheme is a maximum of 4GB to support 128TB of address space.
		ShadowBitmapSize = Align((ShadowSize / PageSize) >> 3, PageSize);

		// Because zeroing 4GB is very slow when unmapping shadow.
		// We keep another 128KB of bits to know which page in the ShadowBitmap have been committed
		// so we just have to zero those page instead of uncommitting the whole 4GB and recommitting it.
		DirtyShadowBitmapSize = Align((ShadowBitmapSize / PageSize) >> 3, PageSize);

		// Let VirtualAlloc decide the best region to reserve. This works around a Windows 10 bug where specifying
		// a base address when reserving large regions can cause extreme system-wide performance degradation.
		ShadowBitmapBase = (UPTRINT)VirtualAlloc(nullptr, ShadowSize + ShadowBitmapSize + DirtyShadowBitmapSize, MEM_RESERVE, PAGE_READWRITE);
		if (!ShadowBitmapBase)
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Failed to reserve shadow memory (err: %d)", GetLastError());
		}

		if (!VirtualAlloc((LPVOID)ShadowBitmapBase, ShadowBitmapSize + DirtyShadowBitmapSize, MEM_COMMIT, PAGE_READWRITE))
		{
			UE_LOGF(LogSanitizerCommon, Fatal, "Failed to commit shadow memory bitmap (err: %d)", GetLastError());
		}

		ShadowBitmapEnd = ShadowBitmapBase + ShadowBitmapSize;
		DirtyShadowBitmapBase = ShadowBitmapEnd;
		DirtyShadowBitmapEnd = DirtyShadowBitmapBase + DirtyShadowBitmapSize;

		// Put the real shadow memory after the bitmaps.
		ShadowBase = DirtyShadowBitmapEnd;
		ShadowEnd = ShadowBase + ShadowSize;
		// Only meaningful for the race detector layout, whose InitShadowMemory() wrapper sets it.
		ShadowClockBase = 0;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void DirtyShadowBitmapPage(UPTRINT ShadowBitmapAddress)
	{
		UPTRINT BitmapPage = (ShadowBitmapAddress - ShadowBitmapBase) >> PageSizeBitShift;

		uint8* DirtyBitmapPtr = (uint8*)(DirtyShadowBitmapBase + (BitmapPage >> 3));
		uint8 PageBit = (uint8)(1 << (BitmapPage & 7));
		checkSlow((UPTRINT)DirtyBitmapPtr < DirtyShadowBitmapEnd && (UPTRINT)DirtyBitmapPtr >= DirtyShadowBitmapBase);
		if ((*DirtyBitmapPtr & PageBit) == 0)
		{
			FPlatformAtomics::InterlockedOr((volatile int8*)DirtyBitmapPtr, (int8)PageBit);
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void ResetShadowBitmap()
	{
		// Scan all dirty bits in the 128KB range so that we know exactly which part of the 4GB shadow bitmap
		// we need to zero out. This is actually a lot faster than uncommitting and recommitting the entire
		// range by the OS.
		constexpr int8 BitCount = sizeof(UPTRINT) << 3;
		for (UPTRINT DirtyPtr = DirtyShadowBitmapBase; DirtyPtr < DirtyShadowBitmapEnd; DirtyPtr += sizeof(UPTRINT))
		{
			UPTRINT DirtyBits = *(UPTRINT*)DirtyPtr;
			if (DirtyBits)
			{
				UPTRINT DirtyPage = ((DirtyPtr - DirtyShadowBitmapBase) << 3) << PageSizeBitShift;

				do
				{
					if (DirtyBits & 1)
					{
						UPTRINT ShadowBitmapAddr = ShadowBitmapBase + DirtyPage;
						memset((void*)ShadowBitmapAddr, 0, PageSize);
					}

					DirtyBits >>= 1;
					DirtyPage += PageSize;
				} while (DirtyBits);

				*(UPTRINT*)DirtyPtr = 0;
			}
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES UPTRINT GetPageSize()
	{
		return PageSize;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool IsShadowMemoryMapped(UPTRINT Base, UPTRINT Size)
	{
		UPTRINT AlignedStart = AlignDown(Base, PageSize);
		UPTRINT AlignedEnd   = Align(Base + Size, PageSize);

		UPTRINT ShadowPageStart = ((AlignedStart - ShadowBase) >> PageSizeBitShift);
		UPTRINT ShadowPageEnd = ((AlignedEnd - ShadowBase) >> PageSizeBitShift);

		for (UPTRINT ShadowPage = ShadowPageStart; ShadowPage < ShadowPageEnd; ++ShadowPage)
		{
			uint8* BitmapPtr = (uint8*)(ShadowBitmapBase + (ShadowPage >> 3));
			uint8 PageBit = (uint8)(1 << (ShadowPage & 7));
			if ((*BitmapPtr & PageBit))
			{
				return true;
			}
		}

		return false;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES const TCHAR* GetCommandLine()
	{
		return ::GetCommandLineW();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES uint16 CaptureStackBackTrace(uint32 FrameToSkip, uint32 FrameToCapture, void** Backtrace)
	{
		return ::RtlCaptureStackBackTrace(FrameToSkip, FrameToCapture, Backtrace, 0);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void ThrottleMemoryAccessesDuringShadowReset()
	{
		if (bIsResettingShadow && ResettingShadowThreadId != ::GetCurrentThreadId())
		{
			// If we're resetting the shadow memory, we delay resuming threads until the reset is done.
			// because we don't want to mess with the bitmap while it's being cleaned up.
			while (bIsResettingShadow)
			{
				Sleep(0);
			}
		}
	}

	// This is how shadow memory typically works, you just commit the page when there's a page fault.
	// But under the debugger, the kernel will send events to the debugger first and all these
	// events are taking a lot of time to process...Waaaayyy too much time.
	// So we only rely on this exception handler when the debugger is not attached or during shadow resets.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static LONG CALLBACK ShadowExceptionHandler(PEXCEPTION_POINTERS ExceptionPointers)
	{
		if (ExceptionPointers->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
			ExceptionPointers->ExceptionRecord->NumberParameters >= 2)
		{
			const uintptr_t Address = (uintptr_t)ExceptionPointers->ExceptionRecord->ExceptionInformation[1];

			// Only handle exception inside the shadow memory address space.
			if (Address >= ShadowBase && Address < ShadowBase + ShadowSize)
			{
				ThrottleMemoryAccessesDuringShadowReset();

				uintptr_t BaseAddress = AlignDown(Address, PageSize);
				uintptr_t Result = (uintptr_t)::VirtualAlloc((LPVOID)BaseAddress, PageSize, MEM_COMMIT, PAGE_READWRITE);
				if (Result == BaseAddress)
				{
					bHasShadowMemoryMapped = true;

					// Mark the page as committed in the bitmap. We use the bitmap when the debugger is
					// present and to track memory usage of the shadow.
					UPTRINT ShadowPage = (BaseAddress - ShadowBase) >> PageSizeBitShift;

					uint8* BitmapPtr = (uint8*)(ShadowBitmapBase + (ShadowPage >> 3));
					uint8 PageBit = (uint8)(1 << (ShadowPage & 7));

					FPlatformAtomics::InterlockedOr((volatile int8*)BitmapPtr, (int8)PageBit);

					DirtyShadowBitmapPage((UPTRINT)BitmapPtr);

					return EXCEPTION_CONTINUE_EXECUTION;
				}
			}
		}

		return EXCEPTION_CONTINUE_SEARCH;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void InstallShadowExceptionHandler()
	{
		AddVectoredExceptionHandler(TRUE, &ShadowExceptionHandler);
	}

	// Commit shadow memory so that we can read and write to it.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES void MapShadowMemory(UPTRINT Base, UPTRINT Size)
	{
		UPTRINT AlignedStart = AlignDown(Base, PageSize);
		UPTRINT AlignedEnd = Align(Base + Size, PageSize);

		UPTRINT ShadowPageStart = ((AlignedStart - ShadowBase) >> PageSizeBitShift);
		UPTRINT ShadowPageEnd = ((AlignedEnd - ShadowBase) >> PageSizeBitShift);

		// Do not apply any modifications on the bitmap before allocating memory
		// since other threads might also want the same memory.
		bool bNeedMapping = false;
		for (UPTRINT ShadowPage = ShadowPageStart; ShadowPage < ShadowPageEnd; ++ShadowPage)
		{
			uint8* BitmapPtr = (uint8*)(ShadowBitmapBase + (ShadowPage >> 3));
			uint8 PageBit = (uint8)(1 << (ShadowPage & 7));
			if ((*BitmapPtr & PageBit) == 0)
			{
				// We found at least one uncommitted region, bail out.
				bNeedMapping = true;
				break;
			}
		}

		if (bNeedMapping)
		{
			ThrottleMemoryAccessesDuringShadowReset();

			VirtualAlloc((void*)AlignedStart, AlignedEnd - AlignedStart, MEM_COMMIT, PAGE_READWRITE);

			bHasShadowMemoryMapped = true;

			// Mark all the committed page in the bitmap in a thread-safe manner.
			// We could unroll this to make it faster but this is not on the critical path anyway.
			for (UPTRINT ShadowPage = ShadowPageStart; ShadowPage < ShadowPageEnd; ShadowPage++)
			{
				uint8* BitmapPtr = (uint8*)(ShadowBitmapBase + (ShadowPage >> 3));
				uint8 PageBit = (uint8)(1 << (ShadowPage & 7));
				if ((*BitmapPtr & PageBit) == 0)
				{
					FPlatformAtomics::InterlockedOr((volatile int8*)BitmapPtr, (int8)PageBit);

					DirtyShadowBitmapPage((UPTRINT)BitmapPtr);
				}
			}
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void UnmapShadowMemory()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Sanitizer::UnmapShadowMemory);

		// This gets set during mapping and mapping can happen even while we unmap
		// so we need to reset the flag first.
		bHasShadowMemoryMapped = false;
		// Decommit the shadow so it goes back to zeros
		VirtualFree((LPVOID*)ShadowBase, ShadowSize, MEM_DECOMMIT);
		ResetShadowBitmap();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES UPTRINT GetShadowMemoryBase()
	{
		return ShadowBase;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES UPTRINT GetShadowMemorySize()
	{
		return ShadowSize;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES UPTRINT GetShadowClockBase()
	{
		return ShadowClockBase;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES uint64 GetShadowMemoryUsage()
	{
		uint64 ShadowPageCount = 0;

		// Scan all dirty bits in the 128KB range so that we know exactly which part of the 4GB shadow bitmap
		// we need to access.
		constexpr int8 BitCount = sizeof(UPTRINT) << 3;
		for (UPTRINT DirtyPtr = DirtyShadowBitmapBase; DirtyPtr < DirtyShadowBitmapEnd; DirtyPtr += sizeof(UPTRINT))
		{
			UPTRINT DirtyBits = *(UPTRINT*)DirtyPtr;
			if (DirtyBits)
			{
				UPTRINT DirtyPage = ((DirtyPtr - DirtyShadowBitmapBase) << 3) << PageSizeBitShift;

				do
				{
					if (DirtyBits & 1)
					{
						UPTRINT ShadowBitmapAddr = ShadowBitmapBase + DirtyPage;

						// Scan the whole 4KB of bits to know how many bits are used
						// which tells us how many shadow pages are committed.
						for (UPTRINT Addr = 0; Addr < PageSize; Addr += 8)
						{
							uint64* Bits = (uint64*)(ShadowBitmapAddr + Addr);

							ShadowPageCount += FMath::CountBits64(*Bits);
						}
					}

					DirtyBits >>= 1;
					DirtyPage += PageSize;
				} while (DirtyBits);
			}
		}

		return ShadowPageCount << PageSizeBitShift;
	}
}

#include "Windows/HideWindowsPlatformTypes.h"

#endif // PLATFORM_WINDOWS && USING_INSTRUMENTATION
