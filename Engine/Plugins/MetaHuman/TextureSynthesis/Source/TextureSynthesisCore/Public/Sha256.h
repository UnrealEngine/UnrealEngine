// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

#define UE_API TEXTURESYNTHESISCORE_API

/**
 * SHA-256 of a byte array as lowercase hex, by the engine's FPlatformMisc::GetSHA256Signature (one implementation on
 * every platform). For the asset checks of the stylization stages (the app's manifests and session files record SHA-256
 * digests of the bundled files) and the tests. Size is 0 to MAX_uint32 bytes, the range of the engine function.
 */
namespace UE::TextureSynthesis
{
UE_API FString Sha256Hex(const void* Data, int64 Size);
UE_API FString Sha256Hex(TConstArrayView<uint8> Bytes);
}

#undef UE_API
