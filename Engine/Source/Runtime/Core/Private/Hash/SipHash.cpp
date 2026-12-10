// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
