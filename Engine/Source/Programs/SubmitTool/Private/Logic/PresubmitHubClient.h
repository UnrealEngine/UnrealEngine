// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Models/PresubmitHubPick.h"

/// The HTTP and JSON side of Presubmit Hub's suggest endpoint; the service decides when to call it.
class FPresubmitHubClient
{
public:
	/// InError is empty when the hub answered with at least one pick.
	using FOnSuggested = TFunction<void(const TArray<FPresubmitHubPick>& InPicks, const FString& InError)>;

	static void Suggest(const FString& InUrl, const FString& InToken, FOnSuggested InOnDone);

	/// Reads the "dialog" picks of a suggestion, or a bare array of picks. Picks come back best first.
	static bool ParseSuggestions(const FString& InJson, TArray<FPresubmitHubPick>& OutPicks, FString& OutError);

	/// The pick's options as Horde's start page query string: "&id-<key>=<value>" each.
	static FString MakeQueryParams(const FPresubmitHubPick& InPick);
};
