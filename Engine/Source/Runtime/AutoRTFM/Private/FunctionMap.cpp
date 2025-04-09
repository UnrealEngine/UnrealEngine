// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "FunctionMap.h"

#include "Atomic.h"
#include "BuildMacros.h"
#include "FastLock.h"
#include "FunctionMapInlines.h"
#include "LockGuard.h"
#include "Utils.h"

#include <cinttypes>
#include <iterator>
#include <map>
#include <stdlib.h>
#include <string.h>

namespace AutoRTFM
{

// Attempts to lookup the "true" function from a dynamically linked import function thunk.
// Returns the pointer to the true function, or nullptr if the function cannot 
// be resolved (or is not an import thunk).
static inline void* FollowRelocation(void* Function)
{
#if AUTORTFM_PLATFORM_WINDOWS
#if defined(_x86_64) || defined(__x86_64__) || defined(_M_X64) || defined(_M_AMD64)
	// Note: Windows has multiple ways to perform relocations:
	// https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#base-relocation-types
	// This handles the only relocation mode currently observed, but may need to
	// support more modes in the future.
	std::byte* Ptr = reinterpret_cast<std::byte*>(Function);
	uint16_t U16;
	memcpy(&U16, Ptr, 2);
	if (U16 == 0x25ff) // jmp qword ptr [rip+<relative-address>]
	{
		uint32_t RelativeAddress;
		memcpy(&RelativeAddress, Ptr+2, 4);
		Ptr += RelativeAddress + 6; // apply relative offset
		memcpy(&Ptr, Ptr, 8);	   // load pointer
		return Ptr;
	}
#endif  // is-x64
#endif  // AUTORTFM_PLATFORM_WINDOWS
	return nullptr;
}

static FFunctionMap* AllocateFunctionMap(size_t Size2n)
{
    size_t TotalSize = offsetof(FFunctionMap, Entries) + (sizeof(FFunctionEntry) << Size2n);
    FFunctionMap* Result = static_cast<FFunctionMap*>(calloc(TotalSize, 1));
    Result->KeyCount = 0;
    Result->Size2n = Size2n;
    Result->IndexMask = (1 << Size2n) - 1;
    Fence(); // Really we just need a store-store fence...
    return Result;
}

static FFunctionMap* RehashFunctionMap(FFunctionMap* Map)
{
	FFunctionMap* NewMap = AllocateFunctionMap(Map->Size2n + 1);
	for (FFunctionEntry* OldEntry = Map->Entries, *FinalEntry = Map->Entries + Map->IndexMask; OldEntry <= FinalEntry; ++OldEntry)
    {
        if (!OldEntry->OldFunction)
        {
            continue;
        }

        // TODO: If hash collisions are slow, we could have a secondary stronger hash here that
		// is used on the second iteration followed by +1 for the subsequent iterations.
        for (size_t Index = FunctionPtrHash(OldEntry->OldFunction, NewMap->Size2n);; Index = (Index + 1) & NewMap->IndexMask)
        {
            FFunctionEntry* NewEntry = NewMap->Entries + Index;
            if (!NewEntry->OldFunction)
            {
                *NewEntry = *OldEntry;
                break;
            }
        }
    }
    NewMap->KeyCount = Map->KeyCount;
	free(Map);
    return NewMap;
}

static void FunctionMapAddImpl(void* OldFunction, void* NewFunction)
{
    FFunctionMap* Map = GlobalData->FunctionMap;
    if (AUTORTFM_UNLIKELY(!Map))
    {
		// We have no function map at all; create an empty map.
        Map = AllocateFunctionMap(/*Size2n=*/ 10);
        GlobalData->FunctionMap = Map;
    }
    else if (AUTORTFM_UNLIKELY(Map->KeyCount * 2 > Map->IndexMask))
    {
		// The function map is above 50% capacity; we need to grow and rehash.
        Map = RehashFunctionMap(Map);
        GlobalData->FunctionMap = Map;
    }

    for (size_t Index = FunctionPtrHash(OldFunction, Map->Size2n);; Index = (Index + 1) & Map->IndexMask)
	{
        FFunctionEntry* Entry = Map->Entries + Index;

        if (!Entry->OldFunction) 
		{
            Entry->OldFunction = OldFunction;
            Entry->NewFunction = NewFunction;
            Map->KeyCount++;
            return;
        }

        if (Entry->OldFunction == OldFunction) 
		{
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

static void* FunctionMapReportError(void* OldFunction, const char* Where)
{
    std::string FunctionDescription = GetFunctionDescription(OldFunction);
	if (Where)
	{
		AUTORTFM_REPORT_ERROR("Could not find function %p '%s' where '%s'.", OldFunction, FunctionDescription.c_str(), Where);
	}
	else
	{
		AUTORTFM_REPORT_ERROR("Could not find function %p '%s'.", OldFunction, FunctionDescription.c_str());
	}
	return nullptr;
}

void* FunctionMapLookupTryFollowingRelocation(void* Function, const char* Where)
{
	if (void* Ptr = FollowRelocation(Function); AUTORTFM_LIKELY(Ptr))
	{
		AUTORTFM_MUST_TAIL return FunctionMapLookup(Ptr, Where);
	}
	AUTORTFM_MUST_TAIL return FunctionMapReportError(Function, Where);
}

void FunctionMapDumpStats()
{
    const FFunctionMap* const Map = GlobalData->FunctionMap;
	size_t MapSlots = 1llu << Map->Size2n;
	AUTORTFM_LOG("Function Map Stats");
	AUTORTFM_LOG("==================");
	AUTORTFM_LOG("Occupancy: %zu entries in %llu slots (load factor %g%%)", 
		         Map->KeyCount, 
		         MapSlots,
				 double(Map->KeyCount * 1000llu / MapSlots) / 10.0);

	std::map<uintptr_t, size_t> CollisionMap; // <probes required to find the function, number of functions>
	for (const FFunctionEntry* Entry = Map->Entries, *FinalEntry = Map->Entries + Map->IndexMask; Entry <= FinalEntry; ++Entry)
	{
		if (Entry->OldFunction)
		{
			uintptr_t ActualIndex = std::distance(Map->Entries, Entry);
			uintptr_t IdealIndex = FunctionPtrHash(Entry->OldFunction, Map->Size2n) & Map->IndexMask;
			// We need to account for wraparound in this calculation.
			uintptr_t Delta = (IdealIndex <= ActualIndex) 
				? ActualIndex - IdealIndex
				: ActualIndex + MapSlots - IdealIndex;
				                                           
			CollisionMap[Delta] += 1;
		}
	}

	for (uintptr_t NumProbes = 0, HighestProbes = CollisionMap.rbegin()->first; NumProbes <= HighestProbes; ++NumProbes)
	{
		AUTORTFM_LOG("%2" PRIuPTR " probes: %zu functions", NumProbes, CollisionMap[NumProbes]); 
	}
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
