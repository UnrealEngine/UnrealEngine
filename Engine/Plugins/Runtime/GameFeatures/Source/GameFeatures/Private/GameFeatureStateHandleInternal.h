// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Containers/Map.h"
#include "GameFeatureTypesFwd.h"

struct FScriptContainerElement;

// TODO move this actually in the private area. For now its in a public header, but in the Engine it will be hidden
class FGameFeatureStateHandleInternal
{
public:
	// Need a default one so other classes and own the handle, and you can append to them
	// TODO possibly the controller owns all instances of handles and we return a handle constructed allowing us to remove this
	FGameFeatureStateHandleInternal() = default;
	FGameFeatureStateHandleInternal(FGameFeatureStateHandleInternal&&) = default;
	FGameFeatureStateHandleInternal& operator=(FGameFeatureStateHandleInternal&& OtherStateHandle) = default;

	~FGameFeatureStateHandleInternal();

	// no copying allowed
	FGameFeatureStateHandleInternal(const FGameFeatureStateHandleInternal& OtherStateHandle) = delete;
	FGameFeatureStateHandleInternal& operator=(const FGameFeatureStateHandleInternal& OtherStateHandle) = delete;

	void TakeOwnership(FGameFeatureStateHandleInternal& StateHandle);

	void AddOrUpdateOwnershipIfHighestDestState(const FString& PluginURL, EGameFeaturePluginState DestPluginState);

	const TArray<FString> GetPlugins() const;
	int GetPluginCount() const;

	void Empty();
	bool IsEmpty() const;

	void Remove(const FString& PluginURL);

	FString ToString() const;

private:
	TMap<FString, EGameFeaturePluginState> StateHandleData;
};
