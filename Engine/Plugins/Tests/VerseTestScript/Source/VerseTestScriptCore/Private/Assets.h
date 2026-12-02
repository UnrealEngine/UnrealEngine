// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Containers/StringFwd.h"
#include "VerseAsset.h"

#include "Assets.generated.h"

UCLASS(MinimalAPI)
class UVerseTestScriptAssetPtr : public UVerseAsset
{
    GENERATED_BODY()
public:
    void SetAssetPath(const FString& InAssetPath);
};