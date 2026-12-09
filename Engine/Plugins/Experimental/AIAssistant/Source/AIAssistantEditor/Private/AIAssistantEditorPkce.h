// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

namespace UE::AIAssistant
{
	// A PKCE (RFC 7636) code verifier and its S256 challenge. The verifier is a secret until the
	// code it protects is redeemed: do not log it.
	struct FPkcePair
	{
		FString Verifier;
		FString Challenge;
	};

	// Base64url without padding, as RFC 7636 asks for.
	FString EncodeBase64Url(TConstArrayView<uint8> Bytes);

	// Returns BASE64URL(SHA256(ASCII(Verifier))), or an empty string when hashing fails.
	FString MakePkceS256Challenge(FStringView Verifier);

	// Make a verifier from 32 random bytes, which encode to the 43 character minimum, and its
	// challenge. Returns unset when the random bytes or the hash cannot be made.
	TOptional<FPkcePair> CreatePkcePair();
}
