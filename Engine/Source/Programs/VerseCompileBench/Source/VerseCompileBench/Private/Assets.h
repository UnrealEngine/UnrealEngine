// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "VerseAsset.h"

#include "Assets.generated.h"

UCLASS(MinimalAPI)
class UVerseAssetPtr : public UVerseAsset
{
	GENERATED_BODY()
public:
	void SetAssetPath(const FString& InAssetPath);
};
