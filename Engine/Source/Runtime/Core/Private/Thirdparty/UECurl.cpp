// Copyright Epic Games, Inc. All Rights Reserved.

#include "ThirdParty/UECurl.h"

#if WITH_CURL_PLATFORM

#include "CoreGlobals.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"

void* CurlDisallowMultithreadedLockAllocate()
{
	return new FCurlDisallowMultithreadedLock();
}

void CurlDisallowMultithreadedLockFree(void* In)
{
	if (!In)
	{
		return;
	}

	FCurlDisallowMultithreadedLock* Lock = (FCurlDisallowMultithreadedLock*)In;
	{
		FScopeLock ScopeLock(&Lock->EnteredLock);
		check(Lock->EnteredCount == 0);
	}
	delete Lock;
}

void CurlDisallowMultithreadedLockLock(void* In)
{
	if (!In)
	{
		return;
	}

	FCurlDisallowMultithreadedLock* Lock = (FCurlDisallowMultithreadedLock*)In;

	const uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();

	FScopeLock ScopeLock(&Lock->EnteredLock);

	TArray<uint64> Callstack;
	if (Lock->EnteredCount == 0 || Lock->ThreadOwner != CurrentThreadId)
	{
		Callstack.SetNum(30);
		uint32 NumFrames = FPlatformStackWalk::CaptureStackBackTrace(Callstack.GetData(), Callstack.Num());
		Callstack.SetNum(NumFrames);
	}
	if (Lock->EnteredCount == 0)
	{
		check(Lock->ThreadOwner == FThread::InvalidThreadId);
		Lock->ThreadOwner = CurrentThreadId;
		Lock->OwnerStack = MoveTemp(Callstack);
	}
	else
	{
		if (Lock->ThreadOwner != CurrentThreadId)
		{
			TStringBuilder<2048> Text;
			Text << TEXT("InternalCookerError: Curl TimeTree accessed from two threads at the same time.");
			Text << TEXT("\nCallstack1:");

			FString HumanReadableString;
			for (const uint64 ProgramCounter : Lock->OwnerStack)
			{
				FProgramCounterSymbolInfoEx SymbolInfo;
				FPlatformStackWalk::ProgramCounterToSymbolInfoEx(ProgramCounter, SymbolInfo);
				FPlatformStackWalk::SymbolInfoToHumanReadableStringEx(SymbolInfo, HumanReadableString);

				Text.Append(TEXT("\n\t"));
				Text.Append(HumanReadableString);
				HumanReadableString.Reset();
			}

			Text << TEXT("\nCallstack2:");
			for (const uint64 ProgramCounter : Callstack)
			{
				FProgramCounterSymbolInfoEx SymbolInfo;
				FPlatformStackWalk::ProgramCounterToSymbolInfoEx(ProgramCounter, SymbolInfo);
				FPlatformStackWalk::SymbolInfoToHumanReadableStringEx(SymbolInfo, HumanReadableString);

				Text.Append(TEXT("\n\t"));
				Text.Append(HumanReadableString);
				HumanReadableString.Reset();
			}

			checkf(false, TEXT("%s"), Text.ToString());
			//UE_LOG(LogCore, Warning, TEXT("%s"), Text.ToString());
		}
	}
	++Lock->EnteredCount;
}

void CurlDisallowMultithreadedLockUnlock(void* In)
{
	if (!In)
	{
		return;
	}

	const uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();

	FCurlDisallowMultithreadedLock* Lock = (FCurlDisallowMultithreadedLock*)In;
	FScopeLock ScopeLock(&Lock->EnteredLock);
	if (Lock->ThreadOwner == CurrentThreadId)
	{
		check(Lock->EnteredCount > 0);
		--Lock->EnteredCount;
		if (Lock->EnteredCount == 0)
		{
			Lock->ThreadOwner = FThread::InvalidThreadId;
			Lock->OwnerStack.Empty();
		}
	}
}

#endif // WITH_CURL_PLATFORM