// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Microsoft/MicrosoftPlatformRandom.h"

#include "AutoRTFM.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Microsoft/WindowsHWrapper.h"
#include "Microsoft/AllowMicrosoftPlatformTypes.h"
	#include <bcrypt.h>
#include "Microsoft/HideMicrosoftPlatformTypes.h"

#pragma comment(lib, "bcrypt.lib")

namespace UE::HAL::Private
{

void MicrosoftGetSecureRandomBytes(void* Dest, SIZE_T Size)
{
	AutoRTFM::RecordOpenWrite(Dest, Size);
	uint8* Out = static_cast<uint8*>(Dest);
	while (Size > 0)
	{
		const ULONG Count = static_cast<ULONG>(FMath::Min<SIZE_T>(Size, MAX_uint32));
		// Use the RNG algorithm pseudo-handle, which threads can call at the same time without waiting on each other.
		// Microsoft documents BCRYPT_USE_SYSTEM_PREFERRED_RNG as the usual choice, but calls made with that flag serialize across threads (measured).
		const NTSTATUS Status = BCryptGenRandom(BCRYPT_RNG_ALG_HANDLE, Out, Count, 0);
		if (!BCRYPT_SUCCESS(Status))
		{
			LowLevelFatalError(TEXT("BCryptGenRandom failed: 0x%08x"), Status);
		}
		Out += Count;
		Size -= Count;
	}
}

} // UE::HAL::Private
