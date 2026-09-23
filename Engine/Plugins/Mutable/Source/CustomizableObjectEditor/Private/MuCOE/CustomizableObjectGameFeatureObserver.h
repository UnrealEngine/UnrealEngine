// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "GameFeatureStateChangeObserver.h"

#include "CustomizableObjectGameFeatureObserver.generated.h"

class UGameFeatureData;

/** Releases the pending-load pins Mutable holds on a plugin's CustomizableObjects when that plugin is unregistered,
  * so the plugin's assets can be garbage collected instead of tripping the leaked-package verification. */
UCLASS()
class UCustomizableObjectGameFeatureObserver : public UObject, public IGameFeatureStateChangeObserver
{
	GENERATED_BODY()

public:
	virtual void OnGameFeatureUnregistering(const UGameFeatureData* GameFeatureData, const FString& PluginName, const FString& PluginURL) override;
};
