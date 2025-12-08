// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Defines.h"
#include "Stack.h"
#include "StlAllocator.h"
#include "Utils.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>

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
			if (auto It = Lookup.find(Entry); It != Lookup.end())
			{
				Handle = *It;
			}
			else
			{
				Entries.Push(Entry);
				AUTORTFM_ASSERT_DEBUG(Entries.Num() <= MaxHandle);
				Handle = static_cast<FHandle>(Entries.Num());
				Lookup.emplace_hint(It, Handle);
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

	using FEntryList = TStack<FEntry, 32>;

	struct FHasher
	{
		using is_transparent = void;
		const FEntryList& Entries;
		size_t operator()(const FEntry& Entry) const
		{
			return (Entry.Parent * 31) ^ Entry.PC;
		}
		size_t operator()(FHandle Handle) const
		{
			const FEntry& Entry = Entries[Handle - 1];
			return operator()(Entry);
		}
	};

	struct FEquality
	{
		using is_transparent = void;
		const FEntryList& Entries;
		size_t operator()(const FEntry& Entry, FHandle Handle) const
		{
			return Entries[Handle - 1] == Entry;
		}
		size_t operator()(FHandle Handle, const FEntry& Entry) const
		{
			return operator()(Entry, Handle);
		}
		size_t operator()(FHandle A, FHandle B) const
		{
			return A == B;
		}
	};

	FEntryList Entries;
	std::unordered_set<FHandle, FHasher, FEquality, StlAllocator<FHandle>> Lookup
	{
		/* bucket_count */ 32,
		/* hash */ FHasher{Entries},
		/* equal */ FEquality{Entries},
	};
};

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
