// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/CoreMiscDefines.h"

#if PLATFORM_WINDOWS && USING_INSTRUMENTATION

#include "Sanitizer/Types.h"
#include "Sanitizer/SanitizerCommon.h"
#include "Sanitizer/RaceDetector.h"
#include "Sanitizer/RaceDetectorTypes.h"
#include "Sanitizer/RaceDetectorInterface.h"
#include "Instrumentation/Defines.h"
#include "Instrumentation/Containers.h"

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"

THIRD_PARTY_INCLUDES_START
#include <detours/detours.h>
#include <winternl.h> // for NTSTATUS
#include <process.h>  // for _beginthreadex
THIRD_PARTY_INCLUDES_END

using namespace UE::Sanitizer;
using namespace UE::Sanitizer::RaceDetector;

namespace UE::Sanitizer::RaceDetector {
	extern void InitializeBoot();
	extern void SanitizerThreadRun(volatile bool& bContinue);
	extern TRefCountPtr<FContext> GetContextByThreadId(uint32 InThreadId);
	extern void WriteToLog(FString&& Message);
	extern bool bRuntimeInitialized;
	constexpr int32 MinStackSize = 256 * 1024;
}

#define START_WINAPI_INSTRUMENTATION(DoIfNotInstrumenting) \
	DWORD OriginalError = GetLastError(); \
	FContext* ContextPtr = GetThreadContext(); \
	if (!FContext::IsValid(ContextPtr) || !ShouldInstrument(*ContextPtr)) \
	{ \
		SetLastError(OriginalError); \
		DoIfNotInstrumenting; \
	} \
	FContext& Context = *ContextPtr; \
	Context.WinInstrumentationDepth++; \
	SetLastError(OriginalError);

#define FINISH_WINAPI_INSTRUMENTATION() \
	Context.WinInstrumentationDepth--;

struct AUTORTFM_DISABLE FInstrumentedStartThreadArgs {
	SAFE_OPERATOR_NEW_DELETE()

	LPVOID RealThreadParameter;
	LPTHREAD_START_ROUTINE RealStartRoutine;
	bool bDetailedLog = false;

	// ClockBank inherited from the CreateThread call
	FClockBank ClockBank;

	// Can't use std::atomic here because it causes reentrancy in the instrumentation
	// during thread shutdown and ends up recreating context we're trying to delete.
	volatile HANDLE ThreadHandle{ nullptr };
};

// This is actually really important since we need to set back the same
// Windows error that came back from the true Windows API call since the
// instrumentation is doing some API calls of its own, we can end up
// resetting the last errors and causing issues in perceived results.
struct FLastErrorPreservationScope
{
	DWORD OriginalError;

	INSTRUMENTATION_FUNCTION_ATTRIBUTES FLastErrorPreservationScope()
		: OriginalError(GetLastError())
	{
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES ~FLastErrorPreservationScope()
	{
		SetLastError(OriginalError);
	}
};

INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD WINAPI InstrumentedStartThread(LPVOID Param)
{
	FInstrumentedStartThreadArgs* ThreadArgs = (FInstrumentedStartThreadArgs*)Param;

	FContext& Context = EnsureCurrentContext();
	Context.ThreadArgs = ThreadArgs;
	{
		FInstrumentationScope InstrumentationScope;
		Context.ClockBank.Acquire(ThreadArgs->ClockBank, _ReturnAddress());

		// Do not try to sync if we reach this before the handle is set from the creating thread
		// it means that CREATE_SUSPENDED was not passed as a flag anyway so we don't need any barrier in that case.
		if (ThreadArgs->ThreadHandle && bRuntimeInitialized)
		{
			// This allows us to sync with ResumeThread if the thread was created in the suspended state.
			FSyncObjectRef Sync = GetSyncObject(Context, ThreadArgs->ThreadHandle);
			Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), ThreadArgs->ThreadHandle, TEXT("InstrumentedStartThread"));
		}

		// We don't increment the clock here since we don't have any associated
		// contextid yet. Clock is incremented when contextid is reserved on first
		// memory access.
	}

	if (ThreadArgs->bDetailedLog)
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] Thread starting at clock %d\n"), Context.ThreadId, Context.CurrentClock());
	}

	// Call the real function.
	DWORD Result = ThreadArgs->RealStartRoutine(ThreadArgs->RealThreadParameter);

	return Result;
}

HANDLE (WINAPI* TrueCreateThread)(LPSECURITY_ATTRIBUTES lpThreadAttributes, SIZE_T dwStackSize, LPTHREAD_START_ROUTINE lpStartAddress, LPVOID lpParameter, DWORD dwCreationFlags, LPDWORD lpThreadId);
INSTRUMENTATION_FUNCTION_ATTRIBUTES HANDLE WINAPI DetouredCreateThread(LPSECURITY_ATTRIBUTES lpThreadAttributes, SIZE_T dwStackSize, LPTHREAD_START_ROUTINE lpStartAddress, LPVOID lpParameter, DWORD dwCreationFlags, LPDWORD lpThreadId)
{
	FContext& Context = EnsureCurrentContext();

	// Make sure threads have enough stack for additional instrumentation depth
	if (dwStackSize != 0 && dwStackSize < UE::Sanitizer::RaceDetector::MinStackSize)
	{
		dwStackSize = UE::Sanitizer::RaceDetector::MinStackSize;
	}

	// If ThreadCreationDepth is non-zero here, we're probably coming from a _beginthreadex call 
	// which was already instrumented. 
	// Pass along the arguments as-they-are as they're already the instrumented arguments.
	if (Context.ThreadCreationDepth > 0)
	{
		return TrueCreateThread(lpThreadAttributes, dwStackSize, lpStartAddress, lpParameter, dwCreationFlags, lpThreadId);
	}

	FInstrumentationScope InstrumentationScope;
	if (ShouldLogDetailed(Context.DetailedLogDepth))
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] Creating thread (current clock %d)\n"), Context.ThreadId, Context.CurrentClock());
	}

	FInstrumentedStartThreadArgs* Args = new FInstrumentedStartThreadArgs;
	Args->RealThreadParameter = lpParameter;
	Args->RealStartRoutine = lpStartAddress;
	Args->ClockBank = Context.ClockBank;
	Args->bDetailedLog = Context.DetailedLogDepth;
	Context.IncrementClock();

	HANDLE Handle = TrueCreateThread(lpThreadAttributes, dwStackSize, InstrumentedStartThread, Args, dwCreationFlags, lpThreadId);
	if (Handle)
	{
		Args->ThreadHandle = Handle;
	}
	return Handle;
}

UPTRINT (WINAPI* True_beginthreadex)(void* security, unsigned stack_size, unsigned(__stdcall* start_address)(void*), void* arglist, unsigned initflag, unsigned* thrdaddr);
INSTRUMENTATION_FUNCTION_ATTRIBUTES UPTRINT WINAPI Detoured_beginthreadex(void* security, unsigned stack_size, unsigned(__stdcall* start_address)(void*), void* arglist, unsigned initflag, unsigned* thrdaddr)
{
	FContext& Context = EnsureCurrentContext();
	FInstrumentationScope InstrumentationScope;
	if (ShouldLogDetailed(Context.DetailedLogDepth))
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] Creating thread (current clock %d)\n"), Context.ThreadId, Context.CurrentClock());
	}

	// Make sure threads have enough stack for additional instrumentation depth
	if (stack_size != 0 && stack_size < UE::Sanitizer::RaceDetector::MinStackSize)
	{
		stack_size = UE::Sanitizer::RaceDetector::MinStackSize;
	}

	FInstrumentedStartThreadArgs* Args = new FInstrumentedStartThreadArgs;
	Args->RealThreadParameter = arglist;
	Args->RealStartRoutine = (LPTHREAD_START_ROUTINE)start_address;
	Args->ClockBank = Context.ClockBank;
	Args->bDetailedLog = Context.DetailedLogDepth;
	Context.IncrementClock();
	
	Context.ThreadCreationDepth++;
	UPTRINT Handle = True_beginthreadex(security, stack_size, (unsigned(__stdcall*)(void*))InstrumentedStartThread, Args, initflag, thrdaddr);
	Context.ThreadCreationDepth--;
	if (Handle)
	{
		Args->ThreadHandle = (HANDLE)Handle;
	}
	return Handle;
}

// Final thread-death instrumentation, called from DetouredNtTerminateThread on the dying thread
// after LdrShutdownThread has run all thread-exit callbacks (FLS destructors, DLL_THREAD_DETACH
// and TLS callbacks). This is the last user-mode code to execute on this thread, so releasing
// the context here guarantees nothing the exit callbacks did goes unrecorded.
// Runs after the CRT's own FLS destructor has torn down this thread's per-thread data, so
// nothing here may call into the CRT.
INSTRUMENTATION_FUNCTION_ATTRIBUTES void InstrumentTerminateCurrentThread()
{
	// Important to guard against trying to access TLS if the runtime has shut down
	// otherwise we might end up with use-after-free during some thread cleanup
	// at application exit.
	if (!bRuntimeInitialized)
	{
		return;
	}

	HANDLE Handle = nullptr;
	if (FContext* ContextPtr = GetThreadContext(); FContext::IsValid(ContextPtr))
	{
		FInstrumentedStartThreadArgs* ThreadArgs = (FInstrumentedStartThreadArgs*)ContextPtr->ThreadArgs;
		if (ThreadArgs)
		{
			// This can only be nullptr if this thread was so quick to execute
			// that the parent thread didn't have a chance to broadcast the
			// thread handle yet.
			while ((Handle = ThreadArgs->ThreadHandle) == nullptr)
			{
				FPlatformProcess::YieldThread();
			}
			delete ThreadArgs;
			ContextPtr->ThreadArgs = nullptr;
		}
	}

	START_WINAPI_INSTRUMENTATION(ReleaseCurrentContext(); return);
	if (Handle)
	{
		// Publish the final clock so that waiters on the thread handle acquire everything this
		// thread did, including the work of the thread-exit callbacks. The kernel only signals
		// the thread handle after NtTerminateThread completes, so waiters are guaranteed to
		// observe this clock.
		FSyncObjectRef Sync = GetSyncObject(Context, Handle);
		Sync->SyncReleaseAsSoleOwner(Context, _ReturnAddress(), Handle, TEXT("NtTerminateThread"));
		Context.IncrementClock();
	}

	// Clean the stack to avoid false positives when it gets reused for another thread. This must
	// happen at the very end of the thread's life because the thread-exit callbacks execute on
	// this stack and would repopulate its shadow after an earlier clean.
	// TLS shadow is NOT cleaned here: LdrShutdownThread already freed the per-module TLS blocks
	// (walking them from here would read freed memory). Their shadow is cleared by
	// DetouredRtlFreeHeap when LdrpFreeTls releases them, which is recorded because this thread's
	// context is still alive at that point.
	ULONG_PTR LowLimit, HighLimit;
	GetCurrentThreadStackLimits(&LowLimit, &HighLimit);
	UE::Sanitizer::RaceDetector::FreeMemoryRange(reinterpret_cast<void*>(LowLimit), HighLimit - LowLimit);

	ReleaseCurrentContext();

	// We released our context so we can't decrement the count now but we can't decrement it
	// before releasing the context because it could cause reentrancy.
	//FINISH_WINAPI_INSTRUMENTATION();
}

typedef NTSTATUS(NTAPI NTTERMINATETHREAD)(HANDLE ThreadHandle, NTSTATUS ExitStatus);
NTTERMINATETHREAD* TrueNtTerminateThread = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES NTSTATUS NTAPI DetouredNtTerminateThread(HANDLE ThreadHandle, NTSTATUS ExitStatus)
{
	// All normal self-exits funnel through here: RtlExitUserThread (thread proc return,
	// ExitThread, _endthreadex, FreeLibraryAndExitThread) runs LdrShutdownThread and then calls
	// NtTerminateThread with a NULL handle.
	// Only handle the self-termination forms that cannot fail and return (NULL or the current
	// thread pseudo handle). A real handle to the current thread could lack THREAD_TERMINATE
	// rights, in which case NtTerminateThread returns and the thread keeps running, so we must
	// not have released its context. Cross-thread terminations pass through untouched.
	if (ThreadHandle == nullptr || ThreadHandle == GetCurrentThread())
	{
		InstrumentTerminateCurrentThread();
	}
	return TrueNtTerminateThread(ThreadHandle, ExitStatus);
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES void AcquireWaitHandle(HANDLE Handle, void* ReturnAddress, const TCHAR* OpName)
{
	FContext& Context = EnsureCurrentContext();

	FSyncObjectRef Sync = GetSyncObject(Context, Handle);
	Sync->SyncAcquire(Context, []() {}, ReturnAddress, Handle, OpName);
	Context.IncrementClock();
}

DWORD(WINAPI* TrueWaitForSingleObject)(HANDLE hHandle, DWORD dwMilliseconds) = WaitForSingleObject;
DWORD(WINAPI* TrueWaitForSingleObjectEx)(HANDLE hHandle, DWORD dwMilliseconds, BOOL bAlertable) = WaitForSingleObjectEx;

INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD WINAPI DetouredWaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds)
{
	// Use the Ex version here to avoid recursing into our other detoured function
	DWORD Result = TrueWaitForSingleObjectEx(hHandle, dwMilliseconds, FALSE);

	START_WINAPI_INSTRUMENTATION(return Result);
	FLastErrorPreservationScope LastErrorScope;
	if (Result == WAIT_OBJECT_0)
	{
		AcquireWaitHandle(hHandle, _ReturnAddress(), TEXT("WaitForSingleObject"));
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD WINAPI DetouredWaitForSingleObjectEx(HANDLE hHandle, DWORD dwMilliseconds, BOOL bAlertable)
{
	DWORD Result = TrueWaitForSingleObjectEx(hHandle, dwMilliseconds, bAlertable);

	START_WINAPI_INSTRUMENTATION(return Result);
	FLastErrorPreservationScope LastErrorScope;

	if (Result == WAIT_OBJECT_0)
	{
		AcquireWaitHandle(hHandle, _ReturnAddress(), TEXT("WaitForSingleObjectEx"));
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

BOOL(WINAPI* TrueSetEvent)(HANDLE hHandle) = SetEvent;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DetouredSetEvent(HANDLE hHandle)
{
	START_WINAPI_INSTRUMENTATION(return TrueSetEvent(hHandle));

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		FSyncObjectRef Sync = GetSyncObject(Context, hHandle);
		Sync->SyncRelease(Context, []() {}, _ReturnAddress(), hHandle, TEXT("SetEvent"));
		Context.IncrementClock();
	}
	BOOL Result = TrueSetEvent(hHandle);

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

BOOL(WINAPI* TrueWaitOnAddress)(volatile VOID* Address, PVOID CompareAddress, SIZE_T AddressSize, DWORD dwMilliseconds) = WaitOnAddress;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DetouredWaitOnAddress(volatile VOID* Address, PVOID CompareAddress, SIZE_T AddressSize, DWORD dwMilliseconds)
{
	BOOL Result = TrueWaitOnAddress(Address, CompareAddress, AddressSize, dwMilliseconds);

	START_WINAPI_INSTRUMENTATION(return Result);
	FLastErrorPreservationScope LastErrorScope;

	if (Result)
	{
		// Prevent spurious wake ups from providing a barrier by making sure the value has changed
		const uint8* Ptr1 = (const uint8*)Address;
		const uint8* Ptr2 = (const uint8*)CompareAddress;

		bool bIsValueChanged = false;
		for (SIZE_T Index = 0; Index < AddressSize; ++Index)
		{
			if (Ptr1[Index] != Ptr2[Index])
			{
				bIsValueChanged = true;
				break;
			}
		}

		if (bIsValueChanged)
		{
			FSyncObjectRef Sync = GetSyncObject(Context, (void*)Address);
			Sync->SyncAcquire(Context, []() {}, _ReturnAddress(), (void*)Address, TEXT("WaitOnAddress"));
			Context.IncrementClock();
		}
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

void (WINAPI* TrueWakeByAddressSingle)(PVOID Address) = WakeByAddressSingle;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredWakeByAddressSingle(PVOID Address)
{
	START_WINAPI_INSTRUMENTATION(TrueWakeByAddressSingle(Address); return);

	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, Address);
		Sync->SyncRelease(Context, []() {}, _ReturnAddress(), Address, TEXT("WakeByAddressSingle"));
		Context.IncrementClock();
	}

	TrueWakeByAddressSingle(Address);

	FINISH_WINAPI_INSTRUMENTATION();
}

void (WINAPI* TrueWakeByAddressAll)(PVOID Address) = WakeByAddressAll;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredWakeByAddressAll(PVOID Address)
{
	START_WINAPI_INSTRUMENTATION(TrueWakeByAddressAll(Address); return);

	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, Address);
		Sync->SyncRelease(Context, []() {}, _ReturnAddress(), Address, TEXT("WakeByAddressAll"));
		Context.IncrementClock();
	}

	TrueWakeByAddressAll(Address);

	FINISH_WINAPI_INSTRUMENTATION();
}

BOOL(WINAPI* TrueTryEnterCriticalSection)(CRITICAL_SECTION* lpCriticalSection) = TryEnterCriticalSection;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DetouredTryEnterCriticalSection(CRITICAL_SECTION* lpCriticalSection)
{
	BOOL Result = TrueTryEnterCriticalSection(lpCriticalSection);

	START_WINAPI_INSTRUMENTATION(return Result);
	FLastErrorPreservationScope LastErrorScope;

	// If we entered the critical section, we are now the sole owner.
	if (Result)
	{
		FSyncObjectRef Sync = GetSyncObject(Context, lpCriticalSection);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), lpCriticalSection, TEXT("TryEnterCriticalSection"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

void(WINAPI* TrueEnterCriticalSection)(CRITICAL_SECTION* lpCriticalSection) = EnterCriticalSection;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredEnterCriticalSection(CRITICAL_SECTION* lpCriticalSection)
{
	TrueEnterCriticalSection(lpCriticalSection);

	START_WINAPI_INSTRUMENTATION(return);
	FLastErrorPreservationScope LastErrorScope;

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		// We are now the sole owner.
		FSyncObjectRef Sync = GetSyncObject(Context, lpCriticalSection);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), lpCriticalSection, TEXT("EnterCriticalSection"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
}

void (WINAPI* TrueLeaveCriticalSection)(CRITICAL_SECTION* lpCriticalSection) = LeaveCriticalSection;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredLeaveCriticalSection(CRITICAL_SECTION* lpCriticalSection)
{
	START_WINAPI_INSTRUMENTATION(TrueLeaveCriticalSection(lpCriticalSection); return);

	{
		FLastErrorPreservationScope LastErrorScope;
		// Assume this is called with the right semantics, i.e. that we are actual
		// owners of the critical section.
		FSyncObjectRef Sync = GetSyncObject(Context, lpCriticalSection);
		Sync->SyncReleaseAsSoleOwner(Context, _ReturnAddress(), lpCriticalSection, TEXT("LeaveCriticalSection"));
		Context.IncrementClock();
	}
	TrueLeaveCriticalSection(lpCriticalSection);

	FINISH_WINAPI_INSTRUMENTATION();
}

// SRW locks.
void (WINAPI* TrueAcquireSRWLockShared)(PSRWLOCK SRWLock) = AcquireSRWLockShared;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredAcquireSRWLockShared(PSRWLOCK SRWLock)
{
	TrueAcquireSRWLockShared(SRWLock);

	START_WINAPI_INSTRUMENTATION(return);
	FLastErrorPreservationScope LastErrorScope;

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), SRWLock, TEXT("AcquireSRWLockShared"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
}

BOOLEAN(WINAPI* TrueTryAcquireSRWLockShared)(PSRWLOCK SRWLock) = TryAcquireSRWLockShared;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOLEAN WINAPI DetouredTryAcquireSRWLockShared(PSRWLOCK SRWLock)
{
	BOOLEAN Result = TrueTryAcquireSRWLockShared(SRWLock);
	
	START_WINAPI_INSTRUMENTATION(return Result);

	FLastErrorPreservationScope LastErrorScope;
	if (Result)
	{
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), SRWLock, TEXT("TryAcquireSRWLockShared"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

void (WINAPI* TrueReleaseSRWLockShared)(PSRWLOCK SRWLock) = ReleaseSRWLockShared;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredReleaseSRWLockShared(PSRWLOCK SRWLock)
{
	START_WINAPI_INSTRUMENTATION(TrueReleaseSRWLockShared(SRWLock); return);

	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncRelease(Context, []() {}, _ReturnAddress(), SRWLock, TEXT("ReleaseSRWLockShared"));
		Context.IncrementClock();
	}

	TrueReleaseSRWLockShared(SRWLock);

	FINISH_WINAPI_INSTRUMENTATION();
}

void (WINAPI* TrueAcquireSRWLockExclusive)(PSRWLOCK SRWLock) = AcquireSRWLockExclusive;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredAcquireSRWLockExclusive(PSRWLOCK SRWLock)
{
	TrueAcquireSRWLockExclusive(SRWLock);

	START_WINAPI_INSTRUMENTATION(return);
	FLastErrorPreservationScope LastErrorScope;

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), SRWLock, TEXT("AcquireSRWLockExclusive"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
}

BOOLEAN(WINAPI* TrueTryAcquireSRWLockExclusive)(PSRWLOCK SRWLock) = TryAcquireSRWLockExclusive;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOLEAN WINAPI DetouredTryAcquireSRWLockExclusive(PSRWLOCK SRWLock)
{
	BOOLEAN Result = TrueTryAcquireSRWLockExclusive(SRWLock);

	START_WINAPI_INSTRUMENTATION(return Result);
	FLastErrorPreservationScope LastErrorScope;

	if (Result)
	{
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, _ReturnAddress(), SRWLock, TEXT("TryAcquireSRWLockExclusive"));
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

void (WINAPI* TrueReleaseSRWLockExclusive)(PSRWLOCK SRWLock) = ReleaseSRWLockExclusive;
INSTRUMENTATION_FUNCTION_ATTRIBUTES void WINAPI DetouredReleaseSRWLockExclusive(PSRWLOCK SRWLock)
{
	START_WINAPI_INSTRUMENTATION(TrueReleaseSRWLockExclusive(SRWLock); return);

	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, SRWLock);
		Sync->SyncReleaseAsSoleOwner(Context, _ReturnAddress(), SRWLock, TEXT("ReleaseSRWLockExclusive"));
		Context.IncrementClock();
	}

	TrueReleaseSRWLockExclusive(SRWLock);

	FINISH_WINAPI_INSTRUMENTATION();
}

// Condition variables.
// Sleeping on a condition variable releases the lock and takes it again before returning, without going
// through the functions detoured above, so both steps are recorded here.
INSTRUMENTATION_FUNCTION_ATTRIBUTES void ReleaseLockBeforeSleep(void* Lock, bool bIsShared, void* ReturnAddress, const TCHAR* OpName)
{
	START_WINAPI_INSTRUMENTATION(return);

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, Lock);
		if (bIsShared)
		{
			Sync->SyncRelease(Context, []() {}, ReturnAddress, Lock, OpName);
		}
		else
		{
			Sync->SyncReleaseAsSoleOwner(Context, ReturnAddress, Lock, OpName);
		}
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES void AcquireLockAfterSleep(void* Lock, void* ReturnAddress, const TCHAR* OpName)
{
	START_WINAPI_INSTRUMENTATION(return);

	// The scope is important to make sure the TRefCountPtr is destroyed before we FINISH_WINAPI_INSTRUMENTATION.
	{
		FLastErrorPreservationScope LastErrorScope;
		FSyncObjectRef Sync = GetSyncObject(Context, Lock);
		Sync->SyncAcquireAsSoleOwnerOrReadOwner(Context, ReturnAddress, Lock, OpName);
		Context.IncrementClock();
	}

	FINISH_WINAPI_INSTRUMENTATION();
}

BOOL(WINAPI* TrueSleepConditionVariableSRW)(PCONDITION_VARIABLE ConditionVariable, PSRWLOCK SRWLock, DWORD dwMilliseconds, ULONG Flags) = SleepConditionVariableSRW;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DetouredSleepConditionVariableSRW(PCONDITION_VARIABLE ConditionVariable, PSRWLOCK SRWLock, DWORD dwMilliseconds, ULONG Flags)
{
	ReleaseLockBeforeSleep(SRWLock, (Flags & CONDITION_VARIABLE_LOCKMODE_SHARED) != 0, _ReturnAddress(), TEXT("SleepConditionVariableSRW"));

	BOOL Result = TrueSleepConditionVariableSRW(ConditionVariable, SRWLock, dwMilliseconds, Flags);

	// The lock is held again on return, whether the wait succeeded or timed out.
	AcquireLockAfterSleep(SRWLock, _ReturnAddress(), TEXT("SleepConditionVariableSRW"));
	return Result;
}

BOOL(WINAPI* TrueSleepConditionVariableCS)(PCONDITION_VARIABLE ConditionVariable, PCRITICAL_SECTION CriticalSection, DWORD dwMilliseconds) = SleepConditionVariableCS;
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DetouredSleepConditionVariableCS(PCONDITION_VARIABLE ConditionVariable, PCRITICAL_SECTION CriticalSection, DWORD dwMilliseconds)
{
	ReleaseLockBeforeSleep(CriticalSection, false, _ReturnAddress(), TEXT("SleepConditionVariableCS"));

	BOOL Result = TrueSleepConditionVariableCS(ConditionVariable, CriticalSection, dwMilliseconds);

	// The lock is held again on return, whether the wait succeeded or timed out.
	AcquireLockAfterSleep(CriticalSection, _ReturnAddress(), TEXT("SleepConditionVariableCS"));
	return Result;
}

typedef PVOID (STDAPICALLTYPE RTLALLOCATEHEAP)(
	[in]           PVOID  HeapHandle,
	[in, optional] ULONG  Flags,
	[in]           SIZE_T Size
);

RTLALLOCATEHEAP* TrueRtlAllocateHeap = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES LPVOID STDAPICALLTYPE DetouredRtlAllocateHeap(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes)
{
	START_WINAPI_INSTRUMENTATION(return TrueRtlAllocateHeap(hHeap, dwFlags, dwBytes););
	LPVOID Result = TrueRtlAllocateHeap(hHeap, dwFlags, dwBytes);
	FINISH_WINAPI_INSTRUMENTATION();
	return Result;
}

typedef NTSTATUS(STDAPICALLTYPE RTLFREEHEAP)
(
	IN PVOID HeapHandle,
	IN ULONG Flags,								/* optional */
	IN PVOID MemoryPointer
);

RTLFREEHEAP* TrueRtlFreeHeap = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES NTSTATUS STDAPICALLTYPE DetouredRtlFreeHeap(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem)
{
	START_WINAPI_INSTRUMENTATION(return TrueRtlFreeHeap(hHeap, dwFlags, lpMem););

	SIZE_T Size = 0;
	if (lpMem)
	{
		Size = HeapSize(hHeap, dwFlags & HEAP_NO_SERIALIZE, lpMem);
	}
	
	// Free the memory range before freeing the memory to avoid
	// another thread racing with the same address range.
	if (lpMem && Size)
	{
		FreeMemoryRange(lpMem, Size);
	}

	NTSTATUS Result = TrueRtlFreeHeap(hHeap, dwFlags, lpMem);

	FINISH_WINAPI_INSTRUMENTATION();

	return Result;
}

typedef NTSYSAPI PVOID (NTAPI RTLREALLOCATEHEAP)(
	IN PVOID                HeapHandle,
	IN ULONG                Flags,
	IN PVOID                MemoryPointer,
	IN ULONG                Size);

RTLREALLOCATEHEAP* TrueRtlReallocateHeap = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES PVOID NTAPI DetouredRtlReallocateHeap(PVOID hHeap, ULONG dwFlags, PVOID lpMem, ULONG dwBytes)
{
	// Some calls coming to RtlReallocateHeap are actually well inside the deeper functions of RtlAllocateHeap itself.
	// It appears that we can cause recursion and/or corruption if we try to instrument those so just ignore them
	// since these flags are not documented, it's very unlikely that a call using this flag would come from
	// user facing code that we want to instrument.
	if (dwFlags & 0x800000)
	{
		return TrueRtlReallocateHeap(hHeap, dwFlags, lpMem, dwBytes);
	}

	START_WINAPI_INSTRUMENTATION(return TrueRtlReallocateHeap(hHeap, dwFlags, lpMem, dwBytes));

	if (dwFlags & HEAP_REALLOC_IN_PLACE_ONLY)
	{
		// If we reduce the size, technically another thread could come-in and claim the part
        	// of the allocation that we got rid of, so free it before as it's very unlikely
		// that RtlReallocateHeap would fail when trying to reduce the size of an alloc in place.
		// Worst case, it would be possible to miss a race condition in that zone if the reallocate fails
		// and the application still uses that memory after, but that is very unlikely anyway.
		if (lpMem)
		{
			const SIZE_T OldSize = HeapSize(hHeap, dwFlags & HEAP_NO_SERIALIZE, lpMem);

			if (OldSize > dwBytes)
			{
				FreeMemoryRange((void*)((UPTRINT)lpMem + dwBytes), OldSize - dwBytes);
			}
		}

		return TrueRtlReallocateHeap(hHeap, dwFlags, lpMem, dwBytes);
	}

	// We have to always allocate new blocs in order to invalidate the old memory range before it can get reused.
	void* NewPtr = TrueRtlAllocateHeap(hHeap, dwFlags, dwBytes);

	if (lpMem)
	{
		const SIZE_T OldSize = HeapSize(hHeap, dwFlags & HEAP_NO_SERIALIZE, lpMem);
		if (OldSize > 0)
		{
			if (NewPtr)
			{
				FMemory::Memcpy(NewPtr, lpMem, FMath::Min((ULONG)OldSize, dwBytes));
			}

			FreeMemoryRange(lpMem, OldSize);
		}
		TrueRtlFreeHeap(hHeap, dwFlags, lpMem);
	}
	
	FINISH_WINAPI_INSTRUMENTATION();

	return NewPtr;
}

// NtUnmapViewOfSectionEx is the low-level function used by both UnmapViewOfFile and the DLL
// loader (FreeLibrary -> LdrUnloadDll). When virtual memory is unmapped, the address range
// returns to the OS and may be reused for new allocations. Without shadow cleanup, stale
// entries from the old mapping cause false positive race reports.
// See UE-368317: ReadLibraryImportsFromMemory maps DLLs via MapViewOfFile to parse imports,
// then unmaps them. The shadow entries from those reads trip when the VA is reused.
typedef NTSTATUS(NTAPI NTUNMAPVIEWOFSECTIONEX)(HANDLE ProcessHandle, PVOID BaseAddress, ULONG Flags);
NTUNMAPVIEWOFSECTIONEX* TrueNtUnmapViewOfSectionEx = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES NTSTATUS NTAPI DetouredNtUnmapViewOfSectionEx(HANDLE ProcessHandle, PVOID BaseAddress, ULONG Flags)
{
	// Only clean shadow when unmapping from the current process.
	if (BaseAddress && ProcessHandle == GetCurrentProcess())
	{
		START_WINAPI_INSTRUMENTATION(return TrueNtUnmapViewOfSectionEx(ProcessHandle, BaseAddress, Flags));

		MEMORY_BASIC_INFORMATION MemInfo;
		const uint8* Addr = (const uint8*)BaseAddress;
		while (VirtualQuery(Addr, &MemInfo, sizeof(MemInfo)) && MemInfo.AllocationBase == BaseAddress)
		{
			if (MemInfo.State == MEM_COMMIT)
			{
				FreeMemoryRange((void*)Addr, MemInfo.RegionSize);
			}
			Addr += MemInfo.RegionSize;
		}

		NTSTATUS Result = TrueNtUnmapViewOfSectionEx(ProcessHandle, BaseAddress, Flags);

		FINISH_WINAPI_INSTRUMENTATION();
		return Result;
	}

	return TrueNtUnmapViewOfSectionEx(ProcessHandle, BaseAddress, Flags);
}

DWORD SuspendThread(
  [in] HANDLE hThread
);

typedef NTSYSAPI DWORD(NTAPI SUSPENDTHREAD)(IN HANDLE ThreadHandle);

SUSPENDTHREAD* TrueSuspendThread = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD NTAPI DetouredSuspendThread(HANDLE ThreadHandle)
{
	START_WINAPI_INSTRUMENTATION(return TrueSuspendThread(ThreadHandle));

	// Suspend the thread first, then acquire its clock state. Once SuspendThread returns
	// successfully, the target thread is stopped and all its prior memory accesses are
	// visible. This is needed for callstack capture patterns where thread A suspends
	// thread B, reads B's context/stack, then resumes B.
	DWORD result = TrueSuspendThread(ThreadHandle);
	if (result != (DWORD)-1)
	{
		DWORD ThreadId = ::GetThreadId(ThreadHandle);
		TRefCountPtr<FContext> SuspendedThreadContext = GetContextByThreadId(ThreadId);
		if (SuspendedThreadContext)
		{
			Context.ClockBank.Acquire(SuspendedThreadContext->ClockBank, _ReturnAddress());
		}
	}

	FINISH_WINAPI_INSTRUMENTATION();

	return result;
}

DWORD ResumeThread(
  [in] HANDLE hThread
);

typedef NTSYSAPI DWORD(NTAPI RESUMETHREAD)(IN HANDLE ThreadHandle);

RESUMETHREAD* TrueResumeThread = nullptr;
INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD NTAPI DetouredResumeThread(HANDLE ThreadHandle)
{
	START_WINAPI_INSTRUMENTATION(return TrueResumeThread(ThreadHandle));

	// Add a release barrier when thread is resumed to avoid false positive that could happen
	// if something is written between the createthread and the resumethread and then 
	// read by the thread once it is resumed.
	FSyncObjectRef Sync = GetSyncObject(Context, ThreadHandle);
	Sync->SyncReleaseAsSoleOwner(Context, _ReturnAddress(), ThreadHandle, TEXT("ResumeThread"));

	// This handle synchronization of SuspendThread/ResumeThread pairs (e.g. callstack capture)
	// once the thread is already started.
	DWORD ThreadId = ::GetThreadId(ThreadHandle);
	TRefCountPtr<FContext> SuspendedThreadContext = GetContextByThreadId(ThreadId);
	if (SuspendedThreadContext)
	{
		SuspendedThreadContext->ClockBank.Acquire(Context.ClockBank, _ReturnAddress());
	}
	DWORD result = TrueResumeThread(ThreadHandle);

	FINISH_WINAPI_INSTRUMENTATION();

	return result;
}

// Functions we need to detour for race detector.
TArray<TPair<PVOID*, void*>> DetouredFunctions;

INSTRUMENTATION_FUNCTION_ATTRIBUTES void PopulateDetouredFunctions()
{
	if (!DetouredFunctions.IsEmpty())
	{
		return;
	}

	TrueSuspendThread = ::SuspendThread;
	DetouredFunctions.Emplace(&(PVOID&)TrueSuspendThread, DetouredSuspendThread);
	TrueResumeThread = ::ResumeThread;
	DetouredFunctions.Emplace(&(PVOID&)TrueResumeThread, DetouredResumeThread);
	TrueWaitForSingleObject = ::WaitForSingleObject;
	DetouredFunctions.Emplace(&(PVOID&)TrueWaitForSingleObject, DetouredWaitForSingleObject);
	TrueWaitForSingleObjectEx = ::WaitForSingleObjectEx;
	DetouredFunctions.Emplace(&(PVOID&)TrueWaitForSingleObjectEx, DetouredWaitForSingleObjectEx);
	TrueSetEvent = ::SetEvent;
	DetouredFunctions.Emplace(&(PVOID&)TrueSetEvent, DetouredSetEvent);

	TrueWaitOnAddress = ::WaitOnAddress;
	DetouredFunctions.Emplace(&(PVOID&)TrueWaitOnAddress, DetouredWaitOnAddress);
	TrueWakeByAddressSingle = ::WakeByAddressSingle;
	DetouredFunctions.Emplace(&(PVOID&)TrueWakeByAddressSingle, DetouredWakeByAddressSingle);
	TrueWakeByAddressAll = ::WakeByAddressAll;
	DetouredFunctions.Emplace(&(PVOID&)TrueWakeByAddressAll, DetouredWakeByAddressAll);

	TrueLeaveCriticalSection = ::LeaveCriticalSection;
	DetouredFunctions.Emplace(&(PVOID&)TrueLeaveCriticalSection, DetouredLeaveCriticalSection);
	TrueTryEnterCriticalSection = ::TryEnterCriticalSection;
	DetouredFunctions.Emplace(&(PVOID&)TrueTryEnterCriticalSection, DetouredTryEnterCriticalSection);
	TrueEnterCriticalSection = ::EnterCriticalSection;
	DetouredFunctions.Emplace(&(PVOID&)TrueEnterCriticalSection, DetouredEnterCriticalSection);

	TrueAcquireSRWLockShared = ::AcquireSRWLockShared;
	DetouredFunctions.Emplace(&(PVOID&)TrueAcquireSRWLockShared, DetouredAcquireSRWLockShared);
	TrueTryAcquireSRWLockShared = ::TryAcquireSRWLockShared;
	DetouredFunctions.Emplace(&(PVOID&)TrueTryAcquireSRWLockShared, DetouredTryAcquireSRWLockShared);
	TrueReleaseSRWLockShared = ::ReleaseSRWLockShared;
	DetouredFunctions.Emplace(&(PVOID&)TrueReleaseSRWLockShared, DetouredReleaseSRWLockShared);
	TrueAcquireSRWLockExclusive = ::AcquireSRWLockExclusive;
	DetouredFunctions.Emplace(&(PVOID&)TrueAcquireSRWLockExclusive, DetouredAcquireSRWLockExclusive);
	TrueTryAcquireSRWLockExclusive = ::TryAcquireSRWLockExclusive;
	DetouredFunctions.Emplace(&(PVOID&)TrueTryAcquireSRWLockExclusive, DetouredTryAcquireSRWLockExclusive);
	TrueReleaseSRWLockExclusive = ::ReleaseSRWLockExclusive;
	DetouredFunctions.Emplace(&(PVOID&)TrueReleaseSRWLockExclusive, DetouredReleaseSRWLockExclusive);

	TrueSleepConditionVariableSRW = ::SleepConditionVariableSRW;
	DetouredFunctions.Emplace(&(PVOID&)TrueSleepConditionVariableSRW, DetouredSleepConditionVariableSRW);
	TrueSleepConditionVariableCS = ::SleepConditionVariableCS;
	DetouredFunctions.Emplace(&(PVOID&)TrueSleepConditionVariableCS, DetouredSleepConditionVariableCS);

	// Some allocations go directly through the ansi allocator so we need to instrument them
	// to avoid false positives.
	TrueRtlFreeHeap = (RTLFREEHEAP*)GetProcAddress(GetModuleHandleA("ntdll"), "RtlFreeHeap");
	TrueRtlReallocateHeap = (RTLREALLOCATEHEAP*)GetProcAddress(GetModuleHandleA("ntdll"), "RtlReAllocateHeap");
	TrueRtlAllocateHeap = (RTLALLOCATEHEAP*)GetProcAddress(GetModuleHandleA("ntdll"), "RtlAllocateHeap");

	DetouredFunctions.Emplace(&(PVOID&)TrueRtlFreeHeap, DetouredRtlFreeHeap);
	DetouredFunctions.Emplace(&(PVOID&)TrueRtlReallocateHeap, DetouredRtlReallocateHeap);
	DetouredFunctions.Emplace(&(PVOID&)TrueRtlAllocateHeap, DetouredRtlAllocateHeap);

	// Hook NtUnmapViewOfSectionEx to clean up shadow state when memory-mapped views or
	// DLL image sections are unmapped. Covers both UnmapViewOfFile and FreeLibrary paths.
	TrueNtUnmapViewOfSectionEx = (NTUNMAPVIEWOFSECTIONEX*)GetProcAddress(GetModuleHandleA("ntdll"), "NtUnmapViewOfSectionEx");
	if (TrueNtUnmapViewOfSectionEx)
	{
		DetouredFunctions.Emplace(&(PVOID&)TrueNtUnmapViewOfSectionEx, DetouredNtUnmapViewOfSectionEx);
	}
}

namespace UE::Sanitizer::RaceDetector::Platform {

	HANDLE  SanitizerThreadHandle = 0;
	volatile bool bSanitizerThreadContinue = true;

	INSTRUMENTATION_FUNCTION_ATTRIBUTES DWORD WINAPI SanitizerThreadProc(LPVOID lpParameter)
	{
		SanitizerThreadRun(bSanitizerThreadContinue);
		return 0;
	}

	// ------------------------------------------------------------------------------
	// Linear allocator for FSyncObject and FSyncObjectBank.
	// Reserves a large virtual address range upfront, commits pages in chunks on demand,
	// and decommits the entire region in a single syscall on shadow reset.
	// This replaces per-object VirtualAlloc/VirtualFree which is extremely slow at scale.
	// ------------------------------------------------------------------------------
	static uint8*    SyncAllocBase = nullptr;
	static SIZE_T    SyncAllocReservedSize = 0;
	static volatile int64 SyncAllocCommittedSize = 0;
	static volatile int64 SyncAllocOffset = 0;
	static SIZE_T    SyncAllocCommitGranularity = 0;
	static volatile int32 SyncAllocGlobalRefCount = 0;

	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void SyncAllocEnsureCommitted(SIZE_T RequiredSize)
	{
		while ((SIZE_T)SyncAllocCommittedSize < RequiredSize)
		{
			int64 OldCommitted = SyncAllocCommittedSize;
			if ((SIZE_T)OldCommitted >= RequiredSize)
			{
				break;
			}

			int64 NewCommitted = (int64)Align(RequiredSize, SyncAllocCommitGranularity);
			NewCommitted = FMath::Min(NewCommitted, (int64)SyncAllocReservedSize);

			// Commit the pages BEFORE advancing the high-water mark.
			// VirtualAlloc(MEM_COMMIT) is idempotent on already-committed pages,
			// so overlapping commits from concurrent threads are safe.
			void* Result = VirtualAlloc(SyncAllocBase + OldCommitted, (SIZE_T)(NewCommitted - OldCommitted), MEM_COMMIT, PAGE_READWRITE);
			checkf(Result != nullptr, TEXT("SyncObjectAllocator: Failed to commit %llu bytes"), NewCommitted - OldCommitted);

			// Advance the high-water mark. If another thread already advanced past us, that's fine —
			// the pages are committed either way. We loop and re-check.
			FPlatformAtomics::InterlockedCompareExchange(&SyncAllocCommittedSize, NewCommitted, OldCommitted);
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void InitSyncObjectAllocator(SIZE_T ReservedSize, SIZE_T CommitGranularity)
	{
		SyncAllocReservedSize = ReservedSize;
		SyncAllocCommitGranularity = CommitGranularity;
		SyncAllocBase = (uint8*)VirtualAlloc(NULL, ReservedSize, MEM_RESERVE, PAGE_NOACCESS);
		checkf(SyncAllocBase != nullptr, TEXT("SyncObjectAllocator: Failed to reserve %llu bytes of virtual address space"), ReservedSize);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void ShutdownSyncObjectAllocator()
	{
		if (SyncAllocBase)
		{
			VirtualFree(SyncAllocBase, 0, MEM_RELEASE);
			SyncAllocBase = nullptr;
			SyncAllocCommittedSize = 0;
			SyncAllocOffset = 0;
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void* SyncObjectAllocatorAlloc(SIZE_T Size)
	{
		constexpr SIZE_T CacheLineSize = 64;
		const SIZE_T AlignedSize = Align(Size, CacheLineSize);
		const int64 OldOffset = FPlatformAtomics::InterlockedAdd(&SyncAllocOffset, (int64)AlignedSize);

		checkf((SIZE_T)OldOffset + AlignedSize <= SyncAllocReservedSize, TEXT("SyncObjectAllocator: Exceeded reserved size of %llu bytes"), SyncAllocReservedSize);

		SyncAllocEnsureCommitted((SIZE_T)OldOffset + AlignedSize);

		return SyncAllocBase + OldOffset;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncObjectAllocatorReset()
	{
		if (SyncAllocCommittedSize > 0)
		{
			VirtualFree(SyncAllocBase, (SIZE_T)SyncAllocCommittedSize, MEM_DECOMMIT);
		}
		SyncAllocOffset = 0;
		SyncAllocCommittedSize = 0;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncObjectAllocatorAddRef()
	{
		FPlatformAtomics::InterlockedIncrement(&SyncAllocGlobalRefCount);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncObjectAllocatorRelease()
	{
		FPlatformAtomics::InterlockedDecrement(&SyncAllocGlobalRefCount);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES int32 SyncObjectAllocatorGetRefCount()
	{
		return SyncAllocGlobalRefCount;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES SIZE_T SyncObjectAllocatorGetCommittedSize()
	{
		return (SIZE_T)SyncAllocCommittedSize;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool InitializePlatform()
	{
		InstallShadowExceptionHandler();
		
		HideFirstChanceExceptionInVisualStudio();

		PopulateDetouredFunctions();

		SanitizerThreadHandle = CreateThread(
			nullptr,
			0,
			SanitizerThreadProc,
			0,
			0,
			0
		);

		DetourTransactionBegin();
		DetourUpdateThread(GetCurrentThread());

		for (const auto [RealFn, DetouredFn] : DetouredFunctions)
		{
			DetourAttach(RealFn, DetouredFn);
		}

		return DetourTransactionCommit() == NO_ERROR;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool CleanupPlatform()
	{
		bSanitizerThreadContinue = false;
		WaitForSingleObject(SanitizerThreadHandle, INFINITE);
		CloseHandle(SanitizerThreadHandle);

		DetourTransactionBegin();
		DetourUpdateThread(GetCurrentThread());

		for (const auto [RealFn, DetouredFn] : DetouredFunctions)
		{
			DetourDetach(RealFn, DetouredFn);
		}

		const bool bDetached = DetourTransactionCommit() == NO_ERROR;

		// Release the allocator only after the detach took effect (which is at transaction
		// commit, not at DetourDetach) and after in-flight sync object references have drained;
		// threads that entered a detoured function before the detach can still be touching sync
		// objects. Shutdown cleared bRuntimeInitialized and RaceDetectorActive before calling
		// us, so no new references can be taken once the stragglers are done.
		while (SyncObjectAllocatorGetRefCount() > 0)
		{
			SleepMS(1);
		}
		ShutdownSyncObjectAllocator();

		return bDetached;
	}
}

typedef NTSTATUS(NTAPI DBGUIREMOTEBREAKIN)
(
	IN HANDLE hProcess
);

NTSTATUS(NTAPI* TrueDbgUiRemoteBreakin)(HANDLE hProcess);
INSTRUMENTATION_FUNCTION_ATTRIBUTES NTSTATUS NTAPI DetouredDbgUiRemoteBreakin(HANDLE hProcess)
{
        // Notify visual studio as soon as it attaches itself to avoid seeing unhandled exceptions
	// for late attachments.
	Platform::HideFirstChanceExceptionInVisualStudio();

	return TrueDbgUiRemoteBreakin(hProcess);
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES int DetourBootFunctions()
{
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());

	TrueCreateThread = ::CreateThread;
	DetourAttach(&TrueCreateThread, DetouredCreateThread);
	True_beginthreadex = ::_beginthreadex;
	DetourAttach(&True_beginthreadex, Detoured_beginthreadex);
	// All self-exit paths (thread proc return, ExitThread, _endthreadex, FreeLibraryAndExitThread)
	// funnel through NtTerminateThread after LdrShutdownThread, so a single hook covers thread death.
	TrueNtTerminateThread = (NTTERMINATETHREAD*)GetProcAddress(GetModuleHandleA("ntdll"), "NtTerminateThread");
	DetourAttach(&TrueNtTerminateThread, DetouredNtTerminateThread);
	TrueDbgUiRemoteBreakin = (DBGUIREMOTEBREAKIN*)GetProcAddress(GetModuleHandleA("ntdll"), "DbgUiRemoteBreakin");
	DetourAttach(&TrueDbgUiRemoteBreakin, DetouredDbgUiRemoteBreakin);

	LONG Result = DetourTransactionCommit();
	if (Result != NO_ERROR)
	{
		UE_LOGF(LogRaceDetector, Fatal, "Could not install detoured boot functions (error %d)", Result);
		return Result;
	}

	return 0;
}

namespace UE::Sanitizer::RaceDetector::Platform {

	// Pre-static-init boot entry, invoked by the sanitizer front-end when this backend is selected.
	// Thread tracking must hook before any thread is created.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES int BootInitialize()
	{
		InitializeBoot();
		return DetourBootFunctions();
	}
}

#include "Windows/HideWindowsPlatformTypes.h"

#endif // PLATFORM_WINDOWS && USING_INSTRUMENTATION
