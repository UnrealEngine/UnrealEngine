// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Misc/AES.h"

/**
 * AES CTR Mode
 *
 * InitializationVector is the full 16 byte initial counter block.
 * Subject to the usual weaknesses/constraints with CTR, e.g. don't encrypt different data with same key/IV.
 */

namespace UE::Crypto
{

struct FAES_CTR
{
	static constexpr uint32 IVSizeInBytes = 16;

	/**
	 * XOR Data in place with the AES-256-CTR keystream starting at InitializationVector.
	 */
	static CORE_API void Encrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector);

	static void Decrypt(TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector)
	{
		Encrypt(Data, Key, InitializationVector);
	}
};

#if UE_AES_TEST_HOOKS
struct FAESCTRTestHooks
{
	static CORE_API void CryptWithBackend(bool bHardware, TArrayView64<uint8> Data, const FAES::FAESKey& Key, TConstArrayView64<uint8> InitializationVector);
};
#endif

}
