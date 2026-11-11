// Copyright Epic Games, Inc. All Rights Reserved.

#include "Hash/SipHash.h"

#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Guid.h"

namespace UE
{
	FSipHashKey FSipHashKey::MakeRandom()
	{
		// Core has no cross-platform CSPRNG API, so derive the key from GUIDs. A GUID holds at most 122 random bits, fewer when it carries a
		// timestamp: hash two of them and the cycle counter down to 128 bits.
		const FGuid First = FGuid::NewGuid();
		const FGuid Second = FGuid::NewGuid();
		ensureMsgf(First.IsValid() && Second.IsValid() && First != Second, TEXT("FGuid::NewGuid() failed, so the SipHash key is predictable"));
		const uint64 Cycles = FPlatformTime::Cycles64();
		const uint32 Input[] =
		{
			First.A, First.B, First.C, First.D,
			Second.A, Second.B, Second.C, Second.D,
			static_cast<uint32>(Cycles), static_cast<uint32>(Cycles >> 32),
		};
		return FSipHashKey{ SipHash24(FSipHashKey{ 0, 0 }, Input, sizeof(Input)), SipHash24(FSipHashKey{ 0, 1 }, Input, sizeof(Input)) };
	}
}
