// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AppleCryptoKitAESGCM.h"

#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, AppleCryptoKit);

namespace
{
	// AES-GCM fixed sizes, shared with the Swift implementation.
	constexpr int32 AESGCMNonceLength = 12;
	constexpr int32 AESGCMTagLength = 16;

	bool IsValidKeyLength(int32 KeyLength)
	{
		return KeyLength == 16 || KeyLength == 24 || KeyLength == 32;
	}
}

// Implemented in AppleCryptoKitAESGCM.swift and exported as plain C symbols via @_cdecl. All
// buffers are caller-allocated: AES-GCM produces a ciphertext the same length as the plaintext, a
// 16-byte tag and uses a 12-byte nonce, so every output is sized exactly before the call. Each
// function returns an EAppleCryptoKitResult value as its underlying uint8.
extern "C"
{
	uint8 AppleCryptoKit_AESGCM_Seal(
		const uint8* Plaintext, int32 PlaintextLen,
		const uint8* Key, int32 KeyLen,
		const uint8* Nonce, int32 NonceLen,
		const uint8* Aad, int32 AadLen,
		uint8* OutCiphertext,
		uint8* OutTag,
		uint8* OutNonce);

	uint8 AppleCryptoKit_AESGCM_Open(
		const uint8* Ciphertext, int32 CiphertextLen,
		const uint8* Key, int32 KeyLen,
		const uint8* Nonce, int32 NonceLen,
		const uint8* Tag, int32 TagLen,
		const uint8* Aad, int32 AadLen,
		uint8* OutPlaintext);
}

EAppleCryptoKitResult FAppleCryptoKitAESGCM::Seal(
	TArrayView<const uint8> Plaintext,
	TArrayView<const uint8> Key,
	TArrayView<const uint8> Nonce,
	TArrayView<const uint8> Aad,
	TArray<uint8>& OutCiphertext,
	TArray<uint8>& OutTag,
	TArray<uint8>& OutNonce)
{
	if (!IsValidKeyLength(Key.Num()))
	{
		return EAppleCryptoKitResult::InvalidKey;
	}

	// A supplied nonce must be exactly 12 bytes; an empty nonce means "generate one".
	if (Nonce.Num() != 0 && Nonce.Num() != AESGCMNonceLength)
	{
		return EAppleCryptoKitResult::InvalidNonce;
	}

	OutCiphertext.SetNumUninitialized(Plaintext.Num());
	OutTag.SetNumUninitialized(AESGCMTagLength);
	OutNonce.SetNumUninitialized(AESGCMNonceLength);

	const EAppleCryptoKitResult Result = static_cast<EAppleCryptoKitResult>(AppleCryptoKit_AESGCM_Seal(
		Plaintext.GetData(), Plaintext.Num(),
		Key.GetData(), Key.Num(),
		Nonce.GetData(), Nonce.Num(),
		Aad.GetData(), Aad.Num(),
		OutCiphertext.GetData(),
		OutTag.GetData(),
		OutNonce.GetData()));

	if (Result != EAppleCryptoKitResult::Success)
	{
		OutCiphertext.Reset();
		OutTag.Reset();
		OutNonce.Reset();
	}

	return Result;
}

EAppleCryptoKitResult FAppleCryptoKitAESGCM::Open(
	TArrayView<const uint8> Ciphertext,
	TArrayView<const uint8> Key,
	TArrayView<const uint8> Nonce,
	TArrayView<const uint8> Tag,
	TArrayView<const uint8> Aad,
	TArray<uint8>& OutPlaintext)
{
	if (!IsValidKeyLength(Key.Num()))
	{
		return EAppleCryptoKitResult::InvalidKey;
	}

	if (Nonce.Num() != AESGCMNonceLength)
	{
		return EAppleCryptoKitResult::InvalidNonce;
	}

	if (Tag.Num() != AESGCMTagLength)
	{
		return EAppleCryptoKitResult::InvalidTag;
	}

	// Decrypted plaintext matches the ciphertext length.
	OutPlaintext.SetNumUninitialized(Ciphertext.Num());

	const EAppleCryptoKitResult Result = static_cast<EAppleCryptoKitResult>(AppleCryptoKit_AESGCM_Open(
		Ciphertext.GetData(), Ciphertext.Num(),
		Key.GetData(), Key.Num(),
		Nonce.GetData(), Nonce.Num(),
		Tag.GetData(), Tag.Num(),
		Aad.GetData(), Aad.Num(),
		OutPlaintext.GetData()));

	if (Result != EAppleCryptoKitResult::Success)
	{
		OutPlaintext.Reset();
	}

	return Result;
}
