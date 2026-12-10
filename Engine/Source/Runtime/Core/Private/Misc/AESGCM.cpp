// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AESGCM.h"
#include "Misc/AssertionMacros.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "AESImpl.h"
#include "AESCtrImpl.h"

namespace UE::Crypto
{

bool GAllowAesHardware = true;

static FAutoConsoleVariableRef CVarAllowAesHardware(
	TEXT("crypto.AllowAesHardware"),
	GAllowAesHardware,
	TEXT("Controls the AES hardware path for AES-CTR / AES-GCM."));

bool GAllowArmAesHardware = true;

static FAutoConsoleVariableRef CVarAllowArmAesHardware(
	TEXT("crypto.AllowArmAesHardware"),
	GAllowArmAesHardware,
	TEXT("Controls the ARMv8 AES hardware path for AES-CTR / AES-GCM. Temporary."));

/**
 * GHASH for GCM: the software bitwise GF(2^128) multiply.
 */

/**
 * Y <- Y * H in GF(2^128). Bitwise; processes one bit of Y per iteration.
 */
void GfMul(uint8 (&Y)[16], const uint8 (&H)[16])
{
	uint8 Z[16] = {};
	uint8 V[16];

	FMemory::Memcpy(V, H, sizeof(V));

	for (int32 Bit=0; Bit<128; ++Bit)
	{
		if ((Y[Bit >> 3] & (0x80u >> (Bit & 7))) != 0)
		{
			for (int32 Index=0; Index<16; ++Index)
			{
				Z[Index] ^= V[Index];
			}
		}

		const bool bReduce = (V[15] & 1) != 0;

		for (int32 Index=15; Index>0; --Index)
		{
			V[Index] = (uint8)((V[Index] >> 1) | (V[Index - 1] << 7));
		}

		V[0] >>= 1;

		if (bReduce)
		{
			V[0] ^= 0xE1u;
		}
	}

	FMemory::Memcpy(Y, Z, sizeof(Z));
}

/**
 * Accumulate GHASH_H over Data into Y:
 *
 * For each 16-byte block B (the final block zero-padded), Y = (Y ^ B) * H.
 * Y holds the running hash and must be initialised by the caller.
 */
void GhashAccumulateSW(uint8 (&Y)[16], const uint8 (&H)[16], const uint8* Data, uint64 NumBytes)
{
	for (uint64 Offset=0; Offset<NumBytes; Offset+=16)
	{
		const uint64 Remaining = NumBytes - Offset;
		const uint64 BlockLen = (Remaining < 16) ? Remaining : 16;

		// Bytes past BlockLen are XORed with zero (the padding), so leave them untouched.
		for (uint64 Index=0; Index<BlockLen; ++Index)
		{
			Y[Index] ^= Data[Offset + Index];
		}

		GfMul(Y, H);
	}
}


/**
 * GCM HW support, adapted from ECB implementation.
 */

enum class EGcmBackend : uint8
{
	Software,
	Hardware,
};

/**
 * A GCM operation's AES key schedule, expanded once and reused for the hash subkey H, the CTR keystream, and the tag mask E_K(J0).
 * Holds the software schedule plus, on x86/ARM, the hardware schedule; only the one matching the selected backend is populated.
 */
struct FGcmSchedule
{
	FAesExpandedKey SW;

#if PLATFORM_CPU_X86_FAMILY
	FAesExpandedKeyX86 HW;
#elif PLATFORM_CPU_ARM_FAMILY
	FAesExpandedKeyArm HW;
#endif
};

void ExpandGcmKey(EGcmBackend Backend, const uint8* Key, FGcmSchedule& OutSchedule)
{
#if PLATFORM_CPU_X86_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		AesEncryptExpandX86(&OutSchedule.HW, Key);
		return;
	}
#elif PLATFORM_CPU_ARM_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		AesEncryptExpandArm(&OutSchedule.HW, Key);
		return;
	}
#endif

	AesEncryptExpand(&OutSchedule.SW, Key);
}


void DispatchEncryptBlock(EGcmBackend Backend, const FGcmSchedule& Schedule, const uint8* In, uint8* Out)
{
#if PLATFORM_CPU_X86_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		AesEncryptBlocksX86(Schedule.HW, Out, In, 16);
		return;
	}
#elif PLATFORM_CPU_ARM_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		AesEncryptBlocksArm(Schedule.HW, Out, In, 16);
		return;
	}
#endif

	AesEncryptBlocksSW(Schedule.SW, Out, In, 16);
}

void DispatchGctr(EGcmBackend Backend, const FGcmSchedule& Schedule, const uint8* InitialCounter, uint8* Data, uint64 NumBytes)
{
#if PLATFORM_CPU_X86_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		GctrXorX86(Schedule.HW, InitialCounter, Data, NumBytes);
		return;
	}
#elif PLATFORM_CPU_ARM_FAMILY
	if (Backend == EGcmBackend::Hardware)
	{
		GctrXorArm(Schedule.HW, InitialCounter, Data, NumBytes);
		return;
	}
#endif

	GctrXorSW(Schedule.SW, InitialCounter, Data, NumBytes);
}

/**
 * Hash subkey H = E_K(0^128).
 */
void ComputeHashSubkey(EGcmBackend Backend, const FGcmSchedule& Schedule, uint8 (&OutH)[16])
{
	const uint8 Zero[16] = {};
	DispatchEncryptBlock(Backend, Schedule, Zero, OutH);
}

/**
 * Pre-counter block (spec J0): the fast concat for a 96-bit IV, else the GHASH-based derivation.
 */
void DerivePreCounterBlock(const uint8 (&H)[16], const uint8* IV, uint64 IVNumBytes, uint8 (&OutPreCounter)[16])
{
	if (IVNumBytes == FAES_GCM::IVSizeInBytes)
	{
		FMemory::Memcpy(OutPreCounter, IV, FAES_GCM::IVSizeInBytes);

		OutPreCounter[12] = 0;
		OutPreCounter[13] = 0;
		OutPreCounter[14] = 0;
		OutPreCounter[15] = 1;

		return;
	}

	// J0 = GHASH_H(IV || 0^s || 0^64 || [len(IV) in bits]_64).
	// Pads IV to a block boundary
	uint8 Y[16] = {};
	GhashAccumulateSW(Y, H, IV, IVNumBytes);

	uint8 LenBlock[16] = {};
	const uint64 IVBits = IVNumBytes * 8;

	for (int32 Index=0; Index<8; ++Index)
	{
		LenBlock[15 - Index] = (uint8)(IVBits >> (8 * Index));
	}

	GhashAccumulateSW(Y, H, LenBlock, 16);
	FMemory::Memcpy(OutPreCounter, Y, sizeof(OutPreCounter));
}

/**
 * Full 128-bit tag T = GHASH_H(AAD || pad || C || pad || [len(AAD)]_64 || [len(C)]_64) ^ E_K(J0).
 */
void ComputeGcmTag(EGcmBackend Backend, const FGcmSchedule& Schedule, const uint8 (&H)[16], const uint8 (&PreCounterBlock)[16],
			const uint8* Aad, uint64 AadNumBytes, const uint8* Ciphertext, uint64 CipherNumBytes, uint8 (&OutTag)[16])
{
	// AAD/Ciphertext zero-padded to a block boundary
	uint8 S[16] = {};
	GhashAccumulateSW(S, H, Aad, AadNumBytes);
	GhashAccumulateSW(S, H, Ciphertext, CipherNumBytes);

	uint8 LenBlock[16];
	const uint64 AadBits = AadNumBytes * 8;
	const uint64 CipherBits = CipherNumBytes * 8;

	for (int32 Index=0; Index<8; ++Index)
	{
		LenBlock[7 - Index]  = (uint8)(AadBits >> (8 * Index));
		LenBlock[15 - Index] = (uint8)(CipherBits >> (8 * Index));
	}

	GhashAccumulateSW(S, H, LenBlock, 16);

	uint8 EkJ0[16];
	DispatchEncryptBlock(Backend, Schedule, PreCounterBlock, EkJ0);

	for (int32 Index=0; Index<16; ++Index)
	{
		OutTag[Index] = (uint8)(S[Index] ^ EkJ0[Index]);
	}
}

/**
 * Constant-time equality over Length bytes (no early-out on the first differing byte).
 * Timing side-channel attack mitigation.
 */
bool ConstantTimeEquals(const uint8* A, const uint8* B, uint64 Length)
{
	uint8 Difference = 0;

	for (uint64 Index=0; Index<Length; ++Index)
	{
		Difference |= (uint8)(A[Index] ^ B[Index]);
	}

	return Difference == 0;
}

void GcmEncrypt(EGcmBackend Backend, uint8* Data, uint64 NumBytes, const uint8* Key, const uint8* IV, uint64 IVNumBytes,
		const uint8* Aad, uint64 AadNumBytes, uint8* Tag, uint64 TagNumBytes)
{
	FGcmSchedule Schedule;
	uint8 H[16];
	uint8 PreCounterBlock[16];

	ExpandGcmKey(Backend, Key, Schedule);
	ComputeHashSubkey(Backend, Schedule, H);
	DerivePreCounterBlock(H, IV, IVNumBytes, PreCounterBlock);

	uint8 Counter[16];

	FMemory::Memcpy(Counter, PreCounterBlock, sizeof(Counter));
	Inc32(Counter);
	DispatchGctr(Backend, Schedule, Counter, Data, NumBytes);

	uint8 FullTag[16];

	ComputeGcmTag(Backend, Schedule, H, PreCounterBlock, Aad, AadNumBytes, Data, NumBytes, FullTag);

	const uint64 CopyLen = TagNumBytes < 16 ? TagNumBytes : 16;

	FMemory::Memcpy(Tag, FullTag, (SIZE_T)CopyLen);
}

bool GcmDecrypt(EGcmBackend Backend, uint8* Data, uint64 NumBytes, const uint8* Key, const uint8* IV, uint64 IVNumBytes,
		const uint8* Aad, uint64 AadNumBytes, const uint8* Tag, uint64 TagNumBytes)
{
	FGcmSchedule Schedule;
	uint8 H[16];
	uint8 PreCounterBlock[16];

	ExpandGcmKey(Backend, Key, Schedule);
	ComputeHashSubkey(Backend, Schedule, H);
	DerivePreCounterBlock(H, IV, IVNumBytes, PreCounterBlock);

	// Authenticate ciphertext before decrypt, so no plaintext is produced on failure.
	uint8 FullTag[16];

	ComputeGcmTag(Backend, Schedule, H, PreCounterBlock, Aad, AadNumBytes, Data, NumBytes, FullTag);

	const uint64 CompareLen = TagNumBytes < 16 ? TagNumBytes : 16;

	if (!ConstantTimeEquals(FullTag, Tag, CompareLen))
	{
		return false;
	}

	uint8 Counter[16];

	FMemory::Memcpy(Counter, PreCounterBlock, sizeof(Counter));
	Inc32(Counter);
	DispatchGctr(Backend, Schedule, Counter, Data, NumBytes);

	return true;
}

bool IsHardwareAccelerationEnabled()
{
	if (!GAllowAesHardware)
	{
		return false;
	}

#if PLATFORM_CPU_X86_FAMILY
	return FAES::HasHardwareAcceleration();
#elif PLATFORM_CPU_ARM_FAMILY
	return FAES::HasHardwareAcceleration() && GAllowArmAesHardware;
#else
	return false;
#endif
}

EGcmBackend SelectGcmBackend()
{
	return IsHardwareAccelerationEnabled() ? EGcmBackend::Hardware : EGcmBackend::Software;
}


void FAES_GCM::Encrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector, TArrayView64<uint8> OutAuthTag,
			TConstArrayView64<uint8> AdditionalAuthData)
{
	GcmEncrypt(SelectGcmBackend(), Data.GetData(), (uint64)Data.Num(), Key.Key, InitializationVector.GetData(), (uint64)InitializationVector.Num(),
			AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(), OutAuthTag.GetData(), (uint64)OutAuthTag.Num());
}

bool FAES_GCM::Decrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector, TConstArrayView64<uint8> AuthTag,
			TConstArrayView64<uint8> AdditionalAuthData)
{
	return GcmDecrypt(SelectGcmBackend(), Data.GetData(), (uint64)Data.Num(), Key.Key, InitializationVector.GetData(), (uint64)InitializationVector.Num(),
				AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(), AuthTag.GetData(), (uint64)AuthTag.Num());
}

void FAES_GCM::EncryptFixedIV(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector, TArrayView64<uint8> OutAuthTag,
				TConstArrayView64<uint8> AdditionalAuthData)
{
	checkf(InitializationVector.Num() == IVSizeInBytes, TEXT("FAES_GCM::EncryptFixedIV requires a %u-byte InitializationVector."), IVSizeInBytes);

	GcmEncrypt(SelectGcmBackend(), Data.GetData(), (uint64)Data.Num(), Key.Key, InitializationVector.GetData(), (uint64)InitializationVector.Num(),
			AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(), OutAuthTag.GetData(), (uint64)OutAuthTag.Num());
}

bool FAES_GCM::DecryptFixedIV(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector, TConstArrayView64<uint8> AuthTag,
				TConstArrayView64<uint8> AdditionalAuthData)
{
	checkf(InitializationVector.Num() == IVSizeInBytes, TEXT("FAES_GCM::DecryptFixedIV requires a %u-byte InitializationVector."), IVSizeInBytes);

	return GcmDecrypt(SelectGcmBackend(), Data.GetData(), (uint64)Data.Num(), Key.Key, InitializationVector.GetData(), (uint64)InitializationVector.Num(),
		AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(), AuthTag.GetData(), (uint64)AuthTag.Num());
}


#if UE_AES_TEST_HOOKS
void FAESGCMTestHooks::GhashSoftware(uint8 OutHash[16], const uint8 HashKey[16], TConstArrayView64<uint8> Data)
{
	uint8 Y[16] = {};
	uint8 H[16];

	FMemory::Memcpy(H, HashKey, sizeof(H));
	GhashAccumulateSW(Y, H, Data.GetData(), (uint64)Data.Num());
	FMemory::Memcpy(OutHash, Y, sizeof(Y));
}

void FAESGCMTestHooks::GctrSoftware(TArrayView64<uint8> Data, const FAES::FAESKey& Key, const uint8 InitialCounter[16])
{
	GctrXorSW(Key.Key, InitialCounter, Data.GetData(), (uint64)Data.Num());
}

void FAESGCMTestHooks::GctrHardware(TArrayView64<uint8> Data, const FAES::FAESKey& Key, const uint8 InitialCounter[16])
{
#if PLATFORM_CPU_X86_FAMILY
	GctrXorX86(Key.Key, InitialCounter, Data.GetData(), (uint64)Data.Num());
#elif PLATFORM_CPU_ARM_FAMILY
	GctrXorArm(Key.Key, InitialCounter, Data.GetData(), (uint64)Data.Num());
#else
	GctrXorSW(Key.Key, InitialCounter, Data.GetData(), (uint64)Data.Num());
#endif
}

bool FAESGCMTestHooks::IsAesHardwareAvailable()
{
	return FAES::HasHardwareAcceleration();
}

void FAESGCMTestHooks::GcmEncryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
						TArrayView64<uint8> OutAuthTag, TConstArrayView64<uint8> AdditionalAuthData)
{
	GcmEncrypt((bHardware ? EGcmBackend::Hardware : EGcmBackend::Software), Data.GetData(), (uint64)Data.Num(), Key.Key,
			InitializationVector.GetData(), (uint64)InitializationVector.Num(), AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(),
			OutAuthTag.GetData(), (uint64)OutAuthTag.Num());
}

bool FAESGCMTestHooks::GcmDecryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
						TConstArrayView64<uint8> AuthTag, TConstArrayView64<uint8> AdditionalAuthData)
{
	return GcmDecrypt(bHardware ? EGcmBackend::Hardware : EGcmBackend::Software, Data.GetData(), (uint64)Data.Num(), Key.Key,
				InitializationVector.GetData(), (uint64)InitializationVector.Num(), AdditionalAuthData.GetData(), (uint64)AdditionalAuthData.Num(),
				AuthTag.GetData(), (uint64)AuthTag.Num());
}

#endif

}
