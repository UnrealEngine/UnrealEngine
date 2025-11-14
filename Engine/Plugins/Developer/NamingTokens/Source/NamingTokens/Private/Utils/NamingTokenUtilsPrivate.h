// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"

struct FAssetData;
struct FTopLevelAssetPath;

namespace UE::NamingTokens::Utils::Private
{
	/** Iterate each Naming Tokens blueprint asset, executing a function for each qualifying asset. */
	void ForEachNamingTokensBlueprint(const TFunction<void(const FAssetData& AssetData, const FTopLevelAssetPath& ClassObjectPath)>& Function);
}
