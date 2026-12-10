// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneParsing.h"
#include "Algo/AnyOf.h"

namespace UE::PlayCheckScene
{
bool ParseFiniteNumber(const FString& Text, double& OutValue)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	// IsNumeric passes a lone sign or dot ("-", ".", "-."), which Atod reads as 0: a typo would silently become zero.
	if (Trimmed.IsEmpty() || !Trimmed.IsNumeric() || !Algo::AnyOf(Trimmed, [](const TCHAR Character) { return FChar::IsDigit(Character); }))
	{
		return false;
	}
	OutValue = FCString::Atod(*Trimmed);
	return FMath::IsFinite(OutValue);
}

bool ParseWholeNumber(const FString& Text, int32& OutValue)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || !Trimmed.IsNumeric() || Trimmed.Contains(TEXT(".")))
	{
		return false;
	}
	// strtoll saturates to INT64_MAX/MIN on overflow, which the range check then refuses.
	TCHAR* ParseEnd = nullptr;
	const int64 Parsed = FCString::Strtoi64(*Trimmed, &ParseEnd, 10);
	if (ParseEnd == nullptr || *ParseEnd != TEXT('\0') || Parsed < MIN_int32 || Parsed > MAX_int32)
	{
		return false;
	}
	OutValue = static_cast<int32>(Parsed);
	return true;
}

bool ParseFlag(const FString& Text, bool& OutValue)
{
	const FString Lowered = Text.TrimStartAndEnd().ToLower();
	if (Lowered == TEXT("1") || Lowered == TEXT("true"))
	{
		OutValue = true;
		return true;
	}
	if (Lowered == TEXT("0") || Lowered == TEXT("false"))
	{
		OutValue = false;
		return true;
	}
	return false;
}
}
