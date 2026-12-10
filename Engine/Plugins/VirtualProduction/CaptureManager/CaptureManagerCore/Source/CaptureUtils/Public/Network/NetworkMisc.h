// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

namespace UE::CaptureManager
{

CAPTUREUTILS_API TOptional<FString> GetLocalIpAddress();
CAPTUREUTILS_API TOptional<FString> GetLocalHostName();
CAPTUREUTILS_API FString GetLocalHostNameChecked();
CAPTUREUTILS_API bool LooksLikeIPv4(const FString& InMaybeIPv4);

/**
 * Validates exactly four dot-separated octets of 1-3 ASCII decimal digits in [0-255].
 * Returns an unset optional on success, otherwise an error explaining the invalid syntax.
 */
CAPTUREUTILS_API TOptional<FText> ValidateIPv4Address(const FString& InIpAddress);
CAPTUREUTILS_API TOptional<FText> ValidateHostname(const FString& InHostname);
CAPTUREUTILS_API TOptional<FString> ResolveHostname(const FString& InHostname);

}
