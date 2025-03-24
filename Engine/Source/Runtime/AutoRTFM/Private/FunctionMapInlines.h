// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/AutoRTFMConstants.h"
#include "FunctionMap.h"
#include "Utils.h"

namespace AutoRTFM
{

inline void* FunctionMapLookupSlow(void* OldFunction, const char* Where)
{
	// Instead fall back to the slower function map lookup.
    void* const Result = FunctionMapTryLookup(OldFunction);

	if (AUTORTFM_UNLIKELY(!Result))
	{
		AUTORTFM_MUST_TAIL return FunctionMapLookupTryFollowingRelocation(OldFunction, Where);
	}

	return Result;
}

inline void* FunctionMapLookup(void* OldFunction, const char* Where)
{
	// We use prefix data in our custom LLVM pass to stuff some data just
	// before the address of all open function pointers (that we have
	// definitions for!). We use the special Magic Mike constant in the top
	// 16-bits of the function pointer address as a magic constant check
	// to give us a much higher confidence that there is actually a closed
	// variant pointer residing 8-bytes before our function address.
	uint64_t PrefixData;
	memcpy(&PrefixData, reinterpret_cast<char*>(OldFunction) - sizeof(uint64_t), sizeof(uint64_t));
	if (AUTORTFM_LIKELY(Constants::MagicMike == (PrefixData & 0xffff000000000000)))
	{
		return reinterpret_cast<void*>(PrefixData & 0x0000ffffffffffff);
	}
	// UBSAN adds a type hash prefix to the function as a "prologue" that
	// ends preceding our Magic Mike prefix. They use 0xc105cafe in the
	// lower 32-bits to distinguish the 64-bit word containing their type
	// hash. If we see it, check the preceding 64-bit word for our prefix.
	else if (AUTORTFM_UNLIKELY(0xc105cafe == (PrefixData & 0x00000000ffffffff)))
	{
		memcpy(&PrefixData, reinterpret_cast<char*>(OldFunction) - sizeof(uint64_t) * 2, sizeof(uint64_t));
		if (AUTORTFM_LIKELY(Constants::MagicMike == (PrefixData & 0xffff000000000000)))
		{
			return reinterpret_cast<void*>(PrefixData & 0x0000ffffffffffff);
		}
	}

	AUTORTFM_MUST_TAIL return FunctionMapLookupSlow(OldFunction, Where);
}

template<typename TReturnType, typename... TParameterTypes>
auto FunctionMapLookup(TReturnType (*Function)(TParameterTypes...), const char* Where) -> TReturnType (*)(TParameterTypes...)
{
    return reinterpret_cast<TReturnType (*)(TParameterTypes...)>(FunctionMapLookup(reinterpret_cast<void*>(Function), Where));
}

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
