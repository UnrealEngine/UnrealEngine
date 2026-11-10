// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

#if WITH_EDITOR
namespace UE::PlaySession
{
	/** Splits ?Key=Value?Flag?-Key options for native URL parsing. Empty is allowed; fragments, quotes and control characters are rejected. Failure leaves OutOptions unchanged. */
	ENGINE_API bool ParseUrlOptions(const FString& UrlOptions, TArray<FString>& OutOptions, FText& OutError);
}
#endif
