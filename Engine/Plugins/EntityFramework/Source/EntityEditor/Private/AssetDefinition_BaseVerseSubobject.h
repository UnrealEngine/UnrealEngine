// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetDefinitionDefault.h"

#include "AssetDefinition_BaseVerseSubobject.generated.h"

/**
 * Describes UBaseVerseSubobject and everything derived from it to any tool that resolves class presentation
 * through UAssetDefinitionRegistry, such as the Object Insights class grouping. Catches the Verse subobjects
 * that are neither an entity nor a component, which resolve to their own more derived definitions first.
 */
UCLASS()
class UAssetDefinition_BaseVerseSubobject : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	// UAssetDefinition interface
	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};
