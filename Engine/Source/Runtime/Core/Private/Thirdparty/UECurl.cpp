// Copyright Epic Games, Inc. All Rights Reserved.

#include "ThirdParty/UECurl.h"

#if WITH_CURL_PLATFORM

#include "CoreGlobals.h"
#include "Containers/Map.h"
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

static FCriticalSection GSetTimeTreeLock;
static TMap<void*, void*> GCurlMultiUsedByCurlEasy;
void CurlSetTimeTree(void* Easy, void* Multi, bool bAdded)
{
	FScopeLock SetTimeTreeScopeLock(&GSetTimeTreeLock);
	if (!Multi)
	{
		check(bAdded == false);
		void* ExistingMulti = nullptr;
		GCurlMultiUsedByCurlEasy.RemoveAndCopyValue(Easy, ExistingMulti);
		if (ExistingMulti != nullptr)
		{
			GCurlMultiUsedByCurlEasy.Add(Easy, ExistingMulti);
			FString Message = TEXT("InternalCookerError: a Curl_Easy is being destructed while still in use in the TimeTree for a Curl_Multi.");
			checkf(false, TEXT("%s"), *Message);
		}
	}
	else if (bAdded)
	{
		void*& ExistingMulti = GCurlMultiUsedByCurlEasy.FindOrAdd(Easy, nullptr);
		if (ExistingMulti != nullptr && ExistingMulti != Multi)
		{
			FString Message = TEXT("InternalCookerError: a Curl_Easy is being added to the TimeTree for two Curl_Multis at the same time. Each Curl_Easy is supposed to be used by only one Curl_Multi at once.");
			checkf(false, TEXT("%s"), *Message);
		}
		else
		{
			ExistingMulti = Multi;
		}
	}
	else
	{
		void* ExistingMulti = nullptr;
		GCurlMultiUsedByCurlEasy.RemoveAndCopyValue(Easy, ExistingMulti);
		if (ExistingMulti != Multi && ExistingMulti != nullptr)
		{
			GCurlMultiUsedByCurlEasy.Add(Easy, ExistingMulti);
			FString Message = TEXT("InternalCookerError: a Curl_Easy is being removed from the TimeTree for one Curl_Multi while still in use in the TimeTree for another Curl_Multi. Each Curl_Easy is supposed to be used by only one Curl_Multi at once.");
			checkf(false, TEXT("%s"), *Message);
		}
	}
}


#endif // WITH_CURL_PLATFORM