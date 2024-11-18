// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)
#include "FunctionMap.h"
#include "FunctionMapInlines.h"
#include "ContextInlines.h"
#include "Atomic.h"
#include "FastLock.h"
#include "LockGuard.h"
#include "Utils.h"
#include <stdlib.h>
#include <string.h>

#include "AutoRTFM/AutoRTFMConstants.h"

namespace AutoRTFM
{

// Attempts to lookup the "true" function from a dynamically linked import function thunk.
// Returns the pointer to the true function, or nullptr if the function cannot 
// be resolved (or is not an import thunk).
static inline void* FollowRelocation(void* Function)
{
#if PLATFORM_WINDOWS
#if defined(_x86_64) || defined(__x86_64__) || defined(_M_X64) || defined(_M_AMD64)
	// Note: Windows has multiple ways to perform relocations:
	// https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#base-relocation-types
	// This handles the only relocation mode currently observed, but may need to
	// support more modes in the future.
	std::byte* Ptr = reinterpret_cast<std::byte*>(Function);
	uint16 U16;
	memcpy(&U16, Ptr, 2);
	if (U16 == 0x25ff) // jmp qword ptr [rip+<relative-address>]
	{
		uint32 RelativeAddress;
		memcpy(&RelativeAddress, Ptr+2, 4);
		Ptr += RelativeAddress + 6; // apply relative offset
		memcpy(&Ptr, Ptr, 8);	   // load pointer
		return Ptr;
	}
#endif  // is-x64
#endif  // PLATFORM_WINDOWS
	return nullptr;
}

FFunctionMap* AllocateFunctionMap(size_t Size)
{
    ASSERT(Size && !(Size & (Size - 1)));
    size_t TotalSize = offsetof(FFunctionMap, Entries) + sizeof(FFunctionEntry) * Size;
    FFunctionMap* Result = static_cast<FFunctionMap*>(malloc(TotalSize));
    Result->KeyCount = 0;
    Result->Size = Size;
    Result->IndexMask = Size - 1;
    memset(Result->Entries, 0, sizeof(FFunctionEntry) * Size);
    Fence(); // Really we just need a store-store fence...
    return Result;
}

void FunctionMapAddImpl(void* OldFunction, void* NewFunction)
{
    FFunctionMap* Map = GlobalData->FunctionMap;
    if (!Map)
    {
        Map = AllocateFunctionMap(1024);
        GlobalData->FunctionMap = Map;
    }
    else if (Map->KeyCount * 2 >= Map->Size)
    {
        size_t NewSize = Map->Size * 2;
        FFunctionMap* NewMap = AllocateFunctionMap(NewSize);
        for (size_t OldIndex = 0; OldIndex < Map->Size; OldIndex++)
        {
            FFunctionEntry* OldEntry = Map->Entries + OldIndex;
            if (!OldEntry->OldFunction)
            {
                continue;
            }
            // FIXME: Could have a secondary stronger hash here that is used on the second iteration
            // followed by +1 for the subsequent iterations.
            for (size_t Hash = FunctionPtrHash(OldEntry->OldFunction); ; ++Hash)
            {
                size_t NewIndex = Hash & NewMap->IndexMask;
                FFunctionEntry* NewEntry = NewMap->Entries + NewIndex;
                if (!NewEntry->OldFunction)
                {
                    *NewEntry = *OldEntry;
                    break;
                }
            }
        }
        NewMap->KeyCount = Map->KeyCount;
        GlobalData->FunctionMap = NewMap;
        Map = NewMap;
    }

    for (size_t Hash = FunctionPtrHash(OldFunction); ; ++Hash) {
        size_t Index = Hash & Map->IndexMask;
        FFunctionEntry* Entry = Map->Entries + Index;

        if (!Entry->OldFunction) {
            Entry->OldFunction = OldFunction;
            Entry->NewFunction = NewFunction;
            Map->KeyCount++;
            return;
        }

        if (Entry->OldFunction == OldFunction) {
            Entry->NewFunction = NewFunction;
            return;
        }
    }
}

void FunctionMapAdd(void* OldFunction, void* NewFunction)
{
	if (!OldFunction)
	{
		// Silently ignore null OldFunction to make weak linking easy.
		return;
	}

	InitializeGlobalDataIfNecessary();

	TLockGuard<FFastLock> LockGuard(GlobalData->FunctionMapLock);
	FunctionMapAddImpl(OldFunction, NewFunction);
	if (void* OldRelocated = FollowRelocation(OldFunction))
	{
		FunctionMapAddImpl(OldRelocated, NewFunction);
	}
}

void* FunctionMapLookupTryFollowingRelocation(void* Function, const char* Where)
{
	if (void* Ptr = FollowRelocation(Function); LIKELY(Ptr))
	{
		AUTORTFM_MUST_TAIL return FunctionMapLookup(Ptr, Where);
	}
	AUTORTFM_MUST_TAIL return FunctionMapReportError(Function, Where);
}

void* FunctionMapReportError(void* OldFunction, const char* Where)
{
	if (Where)
	{
		if (ForTheRuntime::IsAutoRTFMAssertOnError())
		{
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Could not find function %p '%s' where '%s'."), OldFunction, *GetFunctionDescription(OldFunction), ANSI_TO_TCHAR(Where));
		}
		else
		{
			ensureMsgf(!ForTheRuntime::IsEnsureOnAbortByLanguageEnabled(), TEXT("Could not find function %p '%s' where '%s'."), OldFunction, *GetFunctionDescription(OldFunction), ANSI_TO_TCHAR(Where));
		}
	}
	else
	{
		if (ForTheRuntime::IsAutoRTFMAssertOnError())
		{
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Could not find function %p '%s'."), OldFunction, *GetFunctionDescription(OldFunction));
		}
		else
		{
			ensureMsgf(!ForTheRuntime::IsEnsureOnAbortByLanguageEnabled(), TEXT("Could not find function %p '%s'."), OldFunction, *GetFunctionDescription(OldFunction));
		}
	}

	FContext* Context = FContext::Get();
	Context->AbortByLanguageAndThrow();
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
