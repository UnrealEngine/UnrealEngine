// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "GameFeaturesToolset.generated.h"

class UGameFeatureAction;
class UGameFeatureData;

/// Provides tools for listing, inspecting, and creating Game Feature Plugins.
UCLASS(BlueprintType, Hidden)
class UGameFeaturesToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/// Returns the names of all Game Feature Plugins currently known to the plugin manager.
	/// A plugin is considered a Game Feature Plugin if it declares "GameFeatures" as a dependency.
	/// @return A sorted list of plugin names.
	UFUNCTION(meta = (AICallable), Category = "GameFeatures")
	static TArray<FString> ListGameFeatures();

	/// Finds and loads the UGameFeatureData asset for the named Game Feature Plugin.
	/// @param PluginName The name of the plugin (e.g. "ShooterCore").
	/// @return The plugin's GameFeatureData asset.
	///   Raises a script error if the plugin does not exist, is not a Game Feature Plugin,
	///   or the data asset cannot be loaded.
	UFUNCTION(meta = (AICallable), Category = "GameFeatures")
	static UGameFeatureData* FindGameFeatureData(const FString& PluginName);

	/// Returns the plugin name associated with a GameFeatureData asset.
	/// @param Data The GameFeatureData asset to query.
	/// @return The plugin name string.
	///   Raises a script error if Data is null.
	UFUNCTION(meta = (AICallable), Category = "GameFeatures")
	static FString GetPluginName(UGameFeatureData* Data);

	/// Returns all GameFeatureActions defined in a GameFeatureData asset.
	/// @param Data The GameFeatureData asset to query.
	/// @return The list of actions.
	///   Raises a script error if Data is null.
	UFUNCTION(meta = (AICallable), Category = "GameFeatures")
	static TArray<UGameFeatureAction*> GetActions(UGameFeatureData* Data);

	/// Creates a new Game Feature Plugin with the given name and description.
	/// This creates the plugin directory structure, writes the .uplugin file, mounts the
	/// plugin, and creates the initial GameFeatureData asset.
	/// This should ONLY be called after getting explicit direction or permission from the user.
	/// @param PluginName The name for the new plugin. Must be unique, non-empty, and contain
	///   only letters, digits, and underscores (e.g. "ShooterCore", not "My-Plugin").
	/// @param Description An optional description for the plugin.
	/// @return The newly created GameFeatureData asset.
	///   Raises a script error if the plugin already exists or any creation step fails.
	UFUNCTION(meta = (AICallable), Category = "GameFeatures")
	static UGameFeatureData* CreateGameFeaturePlugin(
		const FString& PluginName, const FString& Description);
};
