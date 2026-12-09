// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "Interfaces/IPluginManager.h"
#include "GameFeatureStateChangeObserver.h"

#include "VerseClassTypeRegistryGameFeatureObserver.generated.h"

struct FVerseClassTypeRegistry;

// We're using this observer to get notified early enough during the plugin unmounting process to release the Verse types we're holding onto
// before UPackageTools::UnloadPackages runs so that Verse BP classes can get properly cleaned up
UCLASS()
class UVerseClassTypeRegistryGameFeatureObserver : public UObject, public IGameFeatureStateChangeObserver
{
	GENERATED_BODY()
	friend FVerseClassTypeRegistry;

	virtual void OnGameFeatureUnregistering(const UGameFeatureData* GameFeatureData, const FString& PluginName, const FString& PluginURL) override;

	FVerseClassTypeRegistry* Registry = nullptr;
};
