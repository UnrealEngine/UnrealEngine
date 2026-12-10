// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import CryptoKit
import Foundation

// Swift bridge to Apple's CryptoKit AES-GCM.
// These functions are exported with @_cdecl as plain C symbols and called from C++ via the
// extern "C" declarations in AppleCryptoKitAESGCM.cpp. Every buffer is caller-allocated: AES-GCM
// produces a ciphertext the same length as the plaintext, a 16-byte authentication tag, and uses a
// 12-byte nonce, so the C++ side can size each output exactly before calling.

private let AESGCMNonceLength = 12
private let AESGCMTagLength = 16

// Must match EAppleCryptoKitResult in AppleCryptoKitAESGCM.h.
private enum ResultCode: UInt8
{
	case Success = 0
	case InvalidKey = 1
	case InvalidNonce = 2
	case InvalidTag = 3
	case AuthenticationFailed = 4
	case Failure = 5
}

private func ResultCodeForError(_ Error: Error) -> ResultCode
{
	switch Error
	{
	case CryptoKitError.authenticationFailure:
		return .AuthenticationFailed
	case CryptoKitError.incorrectKeySize:
		return .InvalidKey
	default:
		return .Failure
	}
}

@_cdecl("AppleCryptoKit_AESGCM_Seal")
public func AppleCryptoKit_AESGCM_Seal(
	_ Plaintext: UnsafePointer<UInt8>?, _ PlaintextLen: Int32,
	_ Key: UnsafePointer<UInt8>?, _ KeyLen: Int32,
	_ Nonce: UnsafePointer<UInt8>?, _ NonceLen: Int32,
	_ Aad: UnsafePointer<UInt8>?, _ AadLen: Int32,
	_ OutCiphertext: UnsafeMutablePointer<UInt8>?,
	_ OutTag: UnsafeMutablePointer<UInt8>?,
	_ OutNonce: UnsafeMutablePointer<UInt8>?) -> UInt8
{
	// Key, tag and nonce outputs are mandatory. The plaintext may be empty (AES-GCM still
	// authenticates the AAD and produces a tag), and the C++ side passes a null ciphertext buffer
	// in that case, so it is only required when there is plaintext to encrypt.
	guard let Key = Key else
	{
		return ResultCode.InvalidKey.rawValue
	}
	guard let OutTag = OutTag, let OutNonce = OutNonce else
	{
		return ResultCode.Failure.rawValue
	}
	if PlaintextLen > 0 && OutCiphertext == nil
	{
		return ResultCode.Failure.rawValue
	}

	let SymKey = SymmetricKey(data: Data(bytes: Key, count: Int(KeyLen)))
	let PlaintextData = Plaintext.map { Data(bytes: $0, count: Int(PlaintextLen)) } ?? Data()

	do
	{
		// Use the caller-supplied nonce when present (must be 12 bytes), otherwise let CryptoKit
		// generate a random one and hand it back through OutNonce.
		let GCMNonce: AES.GCM.Nonce
		if let Nonce = Nonce, NonceLen == Int32(AESGCMNonceLength)
		{
			GCMNonce = try AES.GCM.Nonce(data: Data(bytes: Nonce, count: Int(NonceLen)))
		}
		else if Nonce == nil || NonceLen == 0
		{
			GCMNonce = AES.GCM.Nonce()
		}
		else
		{
			return ResultCode.InvalidNonce.rawValue
		}

		let SealedBox: AES.GCM.SealedBox
		if let Aad = Aad, AadLen > 0
		{
			SealedBox = try AES.GCM.seal(PlaintextData, using: SymKey, nonce: GCMNonce,
				authenticating: Data(bytes: Aad, count: Int(AadLen)))
		}
		else
		{
			SealedBox = try AES.GCM.seal(PlaintextData, using: SymKey, nonce: GCMNonce)
		}

		if SealedBox.ciphertext.count > 0, let OutCiphertext = OutCiphertext
		{
			SealedBox.ciphertext.copyBytes(to: OutCiphertext, count: SealedBox.ciphertext.count)
		}
		SealedBox.tag.copyBytes(to: OutTag, count: AESGCMTagLength)
		Data(GCMNonce).copyBytes(to: OutNonce, count: AESGCMNonceLength)
		return ResultCode.Success.rawValue
	}
	catch
	{
		return ResultCodeForError(error).rawValue
	}
}

@_cdecl("AppleCryptoKit_AESGCM_Open")
public func AppleCryptoKit_AESGCM_Open(
	_ Ciphertext: UnsafePointer<UInt8>?, _ CiphertextLen: Int32,
	_ Key: UnsafePointer<UInt8>?, _ KeyLen: Int32,
	_ Nonce: UnsafePointer<UInt8>?, _ NonceLen: Int32,
	_ Tag: UnsafePointer<UInt8>?, _ TagLen: Int32,
	_ Aad: UnsafePointer<UInt8>?, _ AadLen: Int32,
	_ OutPlaintext: UnsafeMutablePointer<UInt8>?) -> UInt8
{
	// Key, a 12-byte nonce and a 16-byte tag are mandatory. The plaintext output is only required
	// when there is ciphertext to write back.
	guard let Key = Key else
	{
		return ResultCode.InvalidKey.rawValue
	}
	guard let Nonce = Nonce, NonceLen == Int32(AESGCMNonceLength) else
	{
		return ResultCode.InvalidNonce.rawValue
	}
	guard let Tag = Tag, TagLen == Int32(AESGCMTagLength) else
	{
		return ResultCode.InvalidTag.rawValue
	}
	if CiphertextLen > 0 && OutPlaintext == nil
	{
		return ResultCode.Failure.rawValue
	}

	let SymKey = SymmetricKey(data: Data(bytes: Key, count: Int(KeyLen)))
	let CiphertextData = Ciphertext.map { Data(bytes: $0, count: Int(CiphertextLen)) } ?? Data()
	let TagData = Data(bytes: Tag, count: Int(TagLen))

	do
	{
		let GCMNonce = try AES.GCM.Nonce(data: Data(bytes: Nonce, count: Int(NonceLen)))
		let SealedBox = try AES.GCM.SealedBox(nonce: GCMNonce, ciphertext: CiphertextData, tag: TagData)

		let PlaintextData: Data
		if let Aad = Aad, AadLen > 0
		{
			PlaintextData = try AES.GCM.open(SealedBox, using: SymKey,
				authenticating: Data(bytes: Aad, count: Int(AadLen)))
		}
		else
		{
			PlaintextData = try AES.GCM.open(SealedBox, using: SymKey)
		}

		if PlaintextData.count > 0, let OutPlaintext = OutPlaintext
		{
			PlaintextData.copyBytes(to: OutPlaintext, count: PlaintextData.count)
		}
		return ResultCode.Success.rawValue
	}
	catch
	{
		return ResultCodeForError(error).rawValue
	}
}
