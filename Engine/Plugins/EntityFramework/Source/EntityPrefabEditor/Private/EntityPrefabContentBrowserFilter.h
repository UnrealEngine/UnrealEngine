// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ContentBrowserFrontEndFilterExtension.h"
#include "EntityPrefabContentBrowserFilter.generated.h"

/**
 * Adds a Content Browser filter that shows only compiled entity prefab classes
 */
UCLASS()
class UEntityPrefabContentBrowserFilter : public UContentBrowserFrontEndFilterExtension
{
	GENERATED_BODY()

public:
	virtual void AddFrontEndFilterExtensions(TSharedPtr<class FFrontendFilterCategory> DefaultCategory, TArray<TSharedRef<class FFrontendFilter>>& InOutFilterList) const override;
};
