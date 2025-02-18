// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "WriteLog.h"
#include "Hash/xxhash.h"

namespace AutoRTFM
{

FWriteLog::FHash FWriteLog::Hash(size_t NumWriteEntries) const
{
	FXxHash64Builder Hasher;

	size_t WriteIndex = 0;

	using FSmallValue = uint64;
	FSmallValue SmallValue = 0;

	for(auto Iter = begin(); Iter != end(); ++Iter, ++WriteIndex)
	{
		if (WriteIndex == NumWriteEntries)
		{
			break;
		}

		const FWriteLogEntry& Entry = *Iter;
		if (UNLIKELY(Entry.bNoMemoryValidation))
		{
			continue; // Next write
		}

		if (Entry.Size > sizeof(FSmallValue))
		{
			Hasher.Update(Entry.LogicalAddress, Entry.Size);
		}

		const uintptr_t Address = reinterpret_cast<uintptr_t>(Entry.LogicalAddress);
		switch (Entry.Size)
		{
			case 8:
				if (LIKELY((Address & 7) == 0))
				{
					uint64 Load = *reinterpret_cast<uint64 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
					continue;
				}
				break;

			case 4:
				if (LIKELY((Address & 3) == 0))
				{
					uint32 Load = *reinterpret_cast<uint32 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
					continue;
				}
				break;

			case 2:
				if (LIKELY((Address & 1) == 0))
				{
					uint16 Load = *reinterpret_cast<uint16 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
					continue;
				}
				break;

			case 1:
				SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Entry.LogicalAddress[0]);
				continue;
		}

		// Unaligned / non-POT write.
		for (size_t I = 0; I < Entry.Size; I++)
		{
			SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Entry.LogicalAddress[I]);
		}
	}
	
	Hasher.Update(&SmallValue, sizeof(SmallValue));

	return Hasher.Finalize().Hash;
}

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
