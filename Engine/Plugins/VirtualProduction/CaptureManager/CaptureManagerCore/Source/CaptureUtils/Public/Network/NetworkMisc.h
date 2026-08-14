// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

namespace UE::CaptureManager
{

CAPTUREUTILS_API TOptional<FString> GetLocalIpAddress();
CAPTUREUTILS_API TOptional<FString> GetLocalHostName();
CAPTUREUTILS_API FString GetLocalHostNameChecked();
CAPTUREUTILS_API bool LooksLikeIPv4(const FString& InMaybeIPv4);
CAPTUREUTILS_API TOptional<FText> ValidateIPv4Address(const FString& InIpAddress);
CAPTUREUTILS_API TOptional<FText> ValidateHostname(const FString& InHostname);
CAPTUREUTILS_API TOptional<FString> ResolveHostname(const FString& InHostname);

}