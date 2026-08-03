// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AESCTR.h"
#include "Misc/AESGCM.h"
#include "Misc/AssertionMacros.h"
#include "AESCtrImpl.h"

namespace UE::Crypto
{

enum class ECtrBackend : uint8
{
	Software,
	Hardware,
};

/**
 * Standalone CTR uses the full 128-bit counter increment (contrast GCM's Inc32).
 */
void CtrXor(ECtrBackend Backend, const uint8* Key, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
#if PLATFORM_CPU_X86_FAMILY
	if (Backend == ECtrBackend::Hardware)
	{
		GctrXorX86<Inc128>(Key, InitialCounter, Data, NumBytes);
		return;
	}
#elif PLATFORM_CPU_ARM_FAMILY
	if (Backend == ECtrBackend::Hardware)
	{
		GctrXorArm<Inc128>(Key, InitialCounter, Data, NumBytes);
		return;
	}
#endif

	GctrXorSW<Inc128>(Key, InitialCounter, Data, NumBytes);
}

ECtrBackend SelectCtrBackend()
{
	return IsHardwareAccelerationEnabled() ? ECtrBackend::Hardware : ECtrBackend::Software;
}


void FAES_CTR::Encrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector)
{
	checkf(InitializationVector.Num() == IVSizeInBytes, TEXT("FAES_CTR requires a %u-byte InitializationVector."), IVSizeInBytes);

	CtrXor(SelectCtrBackend(), Key.Key, InitializationVector.GetData(), Data.GetData(), (uint64)Data.Num());
}

#if UE_AES_TEST_HOOKS
void FAESCTRTestHooks::CryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector)
{
	checkf(InitializationVector.Num() == FAES_CTR::IVSizeInBytes, TEXT("FAES_CTR requires a %u-byte InitializationVector."), FAES_CTR::IVSizeInBytes);

	CtrXor(bHardware ? ECtrBackend::Hardware : ECtrBackend::Software, Key.Key, InitializationVector.GetData(), Data.GetData(), (uint64)Data.Num());
}
#endif

}
