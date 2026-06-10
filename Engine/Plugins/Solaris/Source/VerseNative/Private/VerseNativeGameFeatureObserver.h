// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/ObjectMacros.h"

#if WITH_ENGINE
#include "GameFeatureStateChangeObserver.h"
#else
class IGameFeatureStateChangeObserver
{
};
#endif // WITH_ENGINE

#include "VerseNativeGameFeatureObserver.generated.h"

UCLASS()
class UVerseNativeGameFeatureObserver : public UObject, public IGameFeatureStateChangeObserver
{
	GENERATED_BODY()
public:
#if WITH_ENGINE
	virtual void OnGameFeaturePreMounting(const FString& PluginName, const FGameFeaturePluginIdentifier& PluginIdentifier, FGameFeaturePreMountingContext& Context) override;
	virtual void OnGameFeatureRegistering(const UGameFeatureData* GameFeatureData, const FString& PluginName, const FString& PluginURL) override;
#endif
};
