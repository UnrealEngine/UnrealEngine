// Copyright Epic Games, Inc. All Rights Reserved.

#include "Hash/SipHash.h"

#include "HAL/PlatformMisc.h"

namespace UE
{
	FSipHashKey FSipHashKey::MakeRandom()
	{
		uint64 Key[2];
		FPlatformMisc::GetSecureRandomBytes(Key, sizeof(Key));
		return FSipHashKey{ Key[0], Key[1] };
	}
}
