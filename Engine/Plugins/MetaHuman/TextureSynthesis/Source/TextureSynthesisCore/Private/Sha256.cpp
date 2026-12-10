// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sha256.h"

#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformMisc.h"

namespace UE::TextureSynthesis
{
FString Sha256Hex(const void* Data, int64 Size)
{
	checkf(Size >= 0 && Size <= MAX_uint32, TEXT("Sha256Hex takes 0 to %u bytes, not %lld."), MAX_uint32, Size);
	checkf(Data || Size == 0, TEXT("Sha256Hex of %lld bytes has no data."), Size);
	static const uint8 NoBytes = 0;
	FSHA256Signature Signature;
	FPlatformMisc::GetSHA256Signature(Data ? Data : &NoBytes, static_cast<uint32>(Size), Signature);
	return Signature.ToString();
}

FString Sha256Hex(TConstArrayView<uint8> Bytes)
{
	return Sha256Hex(Bytes.GetData(), Bytes.Num());
}
}
