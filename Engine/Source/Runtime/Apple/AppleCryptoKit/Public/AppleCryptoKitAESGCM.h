// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Result of an FAppleCryptoKitAESGCM operation.
 *
 * The values are returned across the Swift boundary, so they must stay in sync with the ResultCode
 * enum in AppleCryptoKitAESGCM.swift.
 */
enum class EAppleCryptoKitResult : uint8
{
	Success = 0,
	/** The key is not 16, 24 or 32 bytes. */
	InvalidKey = 1,
	/** The nonce is not 12 bytes (Seal also accepts an empty nonce). */
	InvalidNonce = 2,
	/** The authentication tag is not 16 bytes. */
	InvalidTag = 3,
	/** Open only: the tag did not verify. The key, nonce or AAD is wrong, or the data was tampered with. */
	AuthenticationFailed = 4,
	/** CryptoKit failed for any other reason. */
	Failure = 5,
};

/**
 * C++ interface over Apple's Swift-only CryptoKit AES-GCM API.
 *
 * The implementation lives in AppleCryptoKitAESGCM.swift and is reached through @_cdecl exports.
 *
 * The key must be 16, 24 or 32 bytes (AES-128/192/256). The nonce is 12 bytes and the
 * authentication tag is 16 bytes.
 */
struct APPLECRYPTOKIT_API FAppleCryptoKitAESGCM
{
	/**
	 * Encrypt and authenticate Plaintext (CryptoKit AES.GCM.seal).
	 *
	 * @param Plaintext	Data to encrypt; may be empty.
	 * @param Key		16/24/32-byte symmetric key.
	 * @param Nonce		12-byte nonce, or empty to have a cryptographically random nonce generated.
	 * @param Aad		Additional authenticated data (authenticated, not encrypted); may be empty.
	 * @param OutCiphertext  Receives the ciphertext (same length as Plaintext).
	 * @param OutTag	Receives the 16-byte authentication tag.
	 * @param OutNonce	Receives the 12-byte nonce that was used (the supplied one, or the generated one).
	 * @return Success, InvalidKey or InvalidNonce for a bad input length, or Failure if CryptoKit fails.
	 */
	static EAppleCryptoKitResult Seal(
		TArrayView<const uint8> Plaintext,
		TArrayView<const uint8> Key,
		TArrayView<const uint8> Nonce,
		TArrayView<const uint8> Aad,
		TArray<uint8>& OutCiphertext,
		TArray<uint8>& OutTag,
		TArray<uint8>& OutNonce);

	/**
	 * Authenticate and decrypt Ciphertext (CryptoKit AES.GCM.open).
	 *
	 * @param Ciphertext   Data to decrypt; may be empty.
	 * @param Key		16/24/32-byte symmetric key.
	 * @param Nonce		12-byte nonce that was used when sealing.
	 * @param Tag		16-byte authentication tag produced when sealing.
	 * @param Aad		Additional authenticated data supplied when sealing; must match or authentication fails. May be empty.
	 * @param OutPlaintext   Receives the decrypted plaintext (same length as Ciphertext).
	 * @return Success, InvalidKey, InvalidNonce or InvalidTag for a bad input length, AuthenticationFailed if
	 *         the tag does not verify, or Failure if CryptoKit fails for another reason.
	 */
	static EAppleCryptoKitResult Open(
		TArrayView<const uint8> Ciphertext,
		TArrayView<const uint8> Key,
		TArrayView<const uint8> Nonce,
		TArrayView<const uint8> Tag,
		TArrayView<const uint8> Aad,
		TArray<uint8>& OutPlaintext);
};
