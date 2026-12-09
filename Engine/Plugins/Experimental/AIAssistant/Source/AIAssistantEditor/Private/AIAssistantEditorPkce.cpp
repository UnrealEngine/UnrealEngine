// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AIAssistantEditorPkce.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "IPlatformCrypto.h"
#include "Misc/Base64.h"
#include "PlatformCryptoTypes.h"
#include "Templates/UniquePtr.h"

namespace UE::AIAssistant
{
	namespace PkcePrivate
	{
		constexpr int32 VerifierByteCount = 32;

		FString MakeS256Challenge(FEncryptionContext& Crypto, FStringView Verifier)
		{
			const FTCHARToUTF8 Utf8Verifier(Verifier.GetData(), Verifier.Len());
			TArray<uint8> Hash;
			if (!Crypto.CalcSHA256(
					MakeArrayView(reinterpret_cast<const uint8*>(Utf8Verifier.Get()), Utf8Verifier.Length()), Hash))
			{
				return FString();
			}
			return EncodeBase64Url(Hash);
		}
	}

	FString EncodeBase64Url(TConstArrayView<uint8> Bytes)
	{
		// FBase64 always pads.
		FString Encoded = FBase64::Encode(Bytes.GetData(), static_cast<uint32>(Bytes.Num()), EBase64Mode::UrlSafe);
		while (Encoded.EndsWith(TEXT("=")))
		{
			Encoded.LeftChopInline(1);
		}
		return Encoded;
	}

	FString MakePkceS256Challenge(FStringView Verifier)
	{
		const TUniquePtr<FEncryptionContext> Crypto = IPlatformCrypto::Get().CreateContext();
		return Crypto.IsValid() ? PkcePrivate::MakeS256Challenge(*Crypto, Verifier) : FString();
	}

	TOptional<FPkcePair> CreatePkcePair()
	{
		const TUniquePtr<FEncryptionContext> Crypto = IPlatformCrypto::Get().CreateContext();
		if (!Crypto.IsValid())
		{
			return {};
		}

		TArray<uint8> RandomBytes;
		RandomBytes.SetNumUninitialized(PkcePrivate::VerifierByteCount);
		if (Crypto->CreateRandomBytes(RandomBytes) != EPlatformCryptoResult::Success)
		{
			return {};
		}

		FPkcePair Pair;
		Pair.Verifier = EncodeBase64Url(RandomBytes);
		Pair.Challenge = PkcePrivate::MakeS256Challenge(*Crypto, Pair.Verifier);
		if (Pair.Challenge.IsEmpty())
		{
			return {};
		}
		return Pair;
	}
}
