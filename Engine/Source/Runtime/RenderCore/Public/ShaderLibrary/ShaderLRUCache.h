// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

template<typename TValue>
class TShaderLRUCache
{
public:
	TValue Find(int32 Key)
	{
		FScopeLock ScopeLock(&Lock);
		for (FEntry& Entry : Entries)
		{
			if (Entry.Key == Key)
			{
				Entry.LastUse = FPlatformTime::Seconds();
				return Entry.Value;
			}
		}

		return TValue();
	}

	/** Stores the value under the key, evicting the oldest entries to fit */
	TValue Add(int32 Key, const TValue& Value, int64 Bytes, int64 CapBytes)
	{
		FScopeLock ScopeLock(&Lock);

		// Another thread may have added the key meanwhile
		for (FEntry& Entry : Entries)
		{
			if (Entry.Key == Key)
			{
				Entry.LastUse = FPlatformTime::Seconds();
				return Entry.Value;
			}
		}

		// A value the cap cannot hold is never cached
		if (Bytes > CapBytes)
		{
			return Value;
		}

		TrimLocked(CapBytes - Bytes, 0.0);

		FEntry& Entry = Entries.AddDefaulted_GetRef();
		Entry.Key = Key;
		Entry.Value = Value;
		Entry.Bytes = Bytes;
		Entry.LastUse = FPlatformTime::Seconds();
		HeldBytes += Bytes;

		return Value;
	}

	int64 Trim(int64 TargetBytes, double Before)
	{
		FScopeLock ScopeLock(&Lock);

		return TrimLocked(TargetBytes, Before);
	}

	int64 GetBytes() const
	{
		FScopeLock ScopeLock(&Lock);

		return HeldBytes;
	}

private:
	struct FEntry
	{
		/** Group the value belongs to */
		int32 Key = INDEX_NONE;

		/** Cached value */
		TValue Value;

		/** Bytes the value was admitted with */
		int64 Bytes = 0;

		/** Seconds of the last use */
		double LastUse = 0.0;
	};

	int64 TrimLocked(int64 TargetBytes, double Before)
	{
		// Oldest first, while over the target or older than the expiry
		while (Entries.Num() > 0)
		{
			int32 Oldest = 0;
			for (int32 i = 1; i < Entries.Num(); i++)
			{
				if (Entries[i].LastUse < Entries[Oldest].LastUse)
				{
					Oldest = i;
				}
			}

			if (HeldBytes <= TargetBytes && Entries[Oldest].LastUse >= Before)
			{
				break;
			}

			HeldBytes -= Entries[Oldest].Bytes;
			Entries.RemoveAtSwap(Oldest);
		}

		return HeldBytes;
	}

	/** Entries in no particular order */
	TArray<FEntry> Entries;

	/** Bytes the entries were admitted with */
	int64 HeldBytes = 0;

	/** Guards the entries */
	mutable FCriticalSection Lock;
};
