// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Misc/AES.h"

/**
 * AES GCM Mode
 *
 * Subject to the usual weakness/constraints of GCM; situation dependent, on usage for e.g. file encryption vs network encryption.
 *
 * Don't exceed 64GB Data per IV, due to 32bit counter.
 * For a random IV (as opposed to deterministic), don't exceed 2^32 messages with same key.
 * Not exhaustive, algorithm limitations should be independently researched/understood prior to use.
 */

namespace UE::Crypto
{

/**
 * True if the AES HW path is both available and enabled by CVars.
 */
CORE_API bool IsHardwareAccelerationEnabled();

struct FAES_GCM
{
	/** Standard 96-bit IV */
	static constexpr uint32 IVSizeInBytes      = 12;

	/** Standard 128-bit tag */
	static constexpr uint32 AuthTagSizeInBytes = 16;


	/**
	 * Encrypts Data in place and writes the tag to OutAuthTag.
	 * Any InitializationVector length.
	 */
	static CORE_API void Encrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
					TArrayView64<uint8> OutAuthTag, TConstArrayView64<uint8> AdditionalAuthData = {});

	/**
	 * Decrypts Data in place. Returns false (and leaves no plaintext) if AuthTag fails to verify.
	 * Any InitializationVector length.
	 */
	static CORE_API bool Decrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
					TConstArrayView64<uint8> AuthTag, TConstArrayView64<uint8> AdditionalAuthData = {});

	/**
	 * Encrypts Data in place and writes the tag to OutAuthTag.
	 * Fixed 96-bit/IVSizeInBytes InitializationVector fast-path.
	 */
	static CORE_API void EncryptFixedIV(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
						TArrayView64<uint8> OutAuthTag, TConstArrayView64<uint8> AdditionalAuthData = {});

	/**
	 * Decrypts Data in place. Returns false (and leaves no plaintext) if AuthTag fails to verify.
	 * Fixed 96-bit/IVSizeInBytes InitializationVector fast-path.
	 */
	static CORE_API bool DecryptFixedIV(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector,
						TConstArrayView64<uint8> AuthTag, TConstArrayView64<uint8> AdditionalAuthData = {});
};

#if UE_AES_TEST_HOOKS
struct FAESGCMTestHooks
{
	static CORE_API void GhashSoftware(uint8 OutHash[16], const uint8 HashKey[16], TConstArrayView64<uint8> Data);

	static CORE_API void GctrSoftware(TArrayView64<uint8> Data, const FAES::FAESKey& Key, const uint8 InitialCounter[16]);

	static CORE_API void GctrHardware(TArrayView64<uint8> Data, const FAES::FAESKey& Key, const uint8 InitialCounter[16]);

	static CORE_API bool IsAesHardwareAvailable();

	static CORE_API void GcmEncryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key,
							TConstArrayView64<uint8> InitializationVector, TArrayView64<uint8> OutAuthTag,
							TConstArrayView64<uint8> AdditionalAuthData = {});

	static CORE_API bool GcmDecryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key,
							TConstArrayView64<uint8> InitializationVector, TConstArrayView64<uint8> AuthTag,
							TConstArrayView64<uint8> AdditionalAuthData = {});
};
#endif

}
