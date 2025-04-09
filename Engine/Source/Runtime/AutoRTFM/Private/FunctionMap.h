// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "GlobalData.h"
#include "Utils.h"

namespace AutoRTFM
{

inline uintptr_t FunctionPtrHash(void* FunctionPtr, size_t HashTableSize2n)
{
	// Use a Fibonacci hash to fold our 64-bit value into a hash-appropriate value.
	// https://probablydance.com/2018/06/16/fibonacci-hashing-the-optimization-that-the-world-forgot-or-a-better-alternative-to-integer-modulo/
	uintptr_t HashBits = reinterpret_cast<uintptr_t>(FunctionPtr);
	// Apply Fibonacci product and preserve the highest bits.
	return (HashBits * 11400714819323198485llu) >> (64 - HashTableSize2n);
}

struct FFunctionEntry
{
    void* OldFunction = nullptr;
	void* NewFunction = nullptr;
};

struct FFunctionMap 
{
	size_t KeyCount;           // The number of elements in the map.
	size_t Size2n;             // The map size as a power-of-two; that is, a Size2n of 10 corresponds to 1024 entries, as 2^10 == 1024.
	size_t IndexMask;          // The map size minus one, for use as a bitmask; a function map with 1024 elements will have an IndexMask of 0x3FF.
    FFunctionEntry Entries[1]; // Actually contains `2 ^ Size2n` elements.
};

// Dumps statistics about the function map to LOG_INFO.
void FunctionMapDumpStats();

void FunctionMapAdd(void* OldFunction, void* NewFunction);

// Attempts to lookup the function through a relocation thunk.
// This is called by FunctionMapLookup(), and should not be called directly.
void* FunctionMapLookupTryFollowingRelocation(void* Function, const char* Where);

inline void* FunctionMapTryLookup(void* OldFunction)
{
    FFunctionMap* Map = GlobalData->FunctionMap;

    if (AUTORTFM_UNLIKELY(!Map))
	{
        return nullptr;
	}

    for (size_t Index = FunctionPtrHash(OldFunction, Map->Size2n);; Index = (Index + 1) & Map->IndexMask) 
	{
        FFunctionEntry* Entry = Map->Entries + Index;

        if (Entry->OldFunction == OldFunction)
        {
            // This races with Add, but in a benign way. If _OldFunction is set and matches our OldFunction but the _NewFunction
            // is nullptr, then it means that an Add is happening right now, and before the Add, this entry would have been nullptr.
            return Entry->NewFunction;
        }

        if (!Entry->OldFunction)
        {
            return nullptr;
        }
    }
}

template<typename TReturnType, typename... TParameterTypes>
auto FunctionMapTryLookup(TReturnType (*Function)(TParameterTypes...)) -> TReturnType (*)(TParameterTypes...)
{
    return reinterpret_cast<TReturnType (*)(TParameterTypes...)>(FunctionMapTryLookup(reinterpret_cast<void*>(Function)));
}

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
