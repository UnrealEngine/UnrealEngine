// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseAsset.generated.h"

UCLASS(MinimalAPI, Abstract, EditInlineNew)
class UVerseAsset : public UObject
{
	GENERATED_BODY()

public:

	const UClass* GetAssetClass() const { return AssetClass; }

protected:

	UPROPERTY()
	TObjectPtr<UClass> AssetClass;
};
