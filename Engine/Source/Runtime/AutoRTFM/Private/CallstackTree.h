// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Defines.h"
#include "HashMap.h"
#include "Stack.h"
#include "Utils.h"

#include <algorithm>
#include <cstdint>

namespace AutoRTFM
{

class AUTORTFM_DISABLE_NO_SANITIZE FCallstackTree final
{
public:
	using FHandle = uint32_t;
	static constexpr FHandle InvalidHandle = 0;
	static constexpr FHandle MaxHandle = ~static_cast<FHandle>(0);

	FHandle Add(size_t StackCount, autortfm_callstack_frame const* StackTrace)
	{
		FHandle Parent = InvalidHandle;
		FHandle Handle = InvalidHandle;
		for (size_t I = 0; I < StackCount; I++)
		{
			FEntry const Entry{Parent, StackTrace[I]};
			if (FHandle& Existing = Lookup.FindOrAdd(Entry))
			{
				Handle = Existing;
			}
			else
			{
				Entries.Push(Entry);
				AUTORTFM_ASSERT_DEBUG(Entries.Num() <= MaxHandle);
				Existing = static_cast<FHandle>(Entries.Num());
				Handle = Existing;
			}

			Parent = Handle;
		}
		return Handle;
	}

	TStack<autortfm_callstack_frame, 8> Get(FHandle Handle)
	{
		TStack<autortfm_callstack_frame, 8> StackTrace;
		while (Handle != InvalidHandle)
		{
			FEntry const& Entry = Entries[Handle - 1];
			StackTrace.Push(Entry.PC);
			Handle = Entry.Parent;
		}
		std::reverse(StackTrace.begin(), StackTrace.end());
		return StackTrace;
	}

private:
	struct FEntry
	{
		FHandle Parent;
		autortfm_callstack_frame PC;
		
		bool operator == (const FEntry&) const = default;
	};

	struct FHasher
	{
		size_t operator()(const FEntry& Entry) const
		{
			return (Entry.Parent * 31) ^ Entry.PC;
		}
	};

	THashMap<FEntry, FHandle, FHasher> Lookup;
	TStack<FEntry, 32> Entries;
};

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
