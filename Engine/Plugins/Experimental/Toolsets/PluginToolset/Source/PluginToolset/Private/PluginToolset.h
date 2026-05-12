// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PluginUtils.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "PluginToolset.generated.h"

struct FPluginTemplateDescription;

/// Metadata about a plugin.
USTRUCT(BlueprintType)
struct FPluginToolsetInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString Description;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	int32 Version = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString VersionName;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString BaseDir;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString ContentDir;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString DescriptorPath;

	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString MountedAssetPath;
};

/// Metadata about a plugin template description.
USTRUCT(BlueprintType)
struct FPluginTemplateDescriptionToolsetInfo
{
	GENERATED_BODY()

	/** Name of this template in the GUI */
	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FText Name;

	/** Description of this template in the GUI */
	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FText Description;

	/** Path to the directory containing template files. */
	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FString OnDiskPath;

	/** Default plugin name. Typically a prefix. */
	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	FText DefaultTemplateName;

	/** Whether or not this template can be used for Engine plugins */
	UPROPERTY(BlueprintReadOnly, Category = "PluginToolset")
	bool bCanBePlacedInEngine = false;
};

/// Tools for creating and querying Unreal plugins
UCLASS(BlueprintType, MinimalAPI)
class UPluginToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:

	// --- Read Methods ---

	/**
	 * Lists the names of all enabled plugins, sorted alphabetically.
	 * @return Sorted array of enabled plugin names.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static TArray<FString> ListEnabledPlugins();

	/**
	 * Lists the names of all discovered plugins (enabled and disabled), sorted alphabetically.
	 * @return Sorted array of discovered plugin names.
	 */
	UFUNCTION(meta = (AICallable), Category = "PluginToolset")
	static TArray<FString> ListDiscoveredPlugins();

	/**
	 * Gets metadata for a discovered plugin, including description, version, base directory,
	 * content directory, descriptor path, and mounted asset path.
	 * Raises an error if no plugin with that name has been discovered.
	 * @param PluginName The name of the plugin.
	 * @return Metadata for the plugin.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static FPluginToolsetInfo GetPluginInfo(const FString& PluginName);

	/**
	 * Checks whether a discovered plugin is currently enabled.
	 * Raises an error if no plugin with that name has been discovered.
	 * @param PluginName The name of the plugin.
	 * @return True if the plugin is enabled, false if it is disabled.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static bool IsEnabled(const FString& PluginName);

	/**
	 * Returns the name of the enabled plugin whose content mount point contains the given asset path.
	 * Accepts full asset paths or mount point prefixes (e.g. /PluginName/ or /Game/Path/To/Asset).
	 * Raises an error if no enabled plugin with content contains the asset.
	 * @param AssetPath The asset or mount point path to look up.
	 * @return The name of the plugin that owns the asset.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static FString GetPluginForAsset(const FString& AssetPath);

	// --- Plugin Templates  ---
	/**
	 * Returns the list of available plugin templates. Pass one of the results to CreatePlugin
	 * to create a new plugin from that template.
	 * @return Array of available plugin template descriptors.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static TArray<FPluginTemplateDescriptionToolsetInfo> GetPluginTemplateDescriptions();

	// --- Plugin Creation ---

	/**
	 * Checks whether the editor settings permit plugin creation from the plugin browser.
	 * Raises an error if plugin creation is disabled.
	 * @return True if plugin creation is allowed, false if it is disabled in Editor Settings.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static bool IsPluginCreationAllowed();

	/**
	 * Validates that PluginName and RelativePluginLocation are acceptable for a new plugin.
	 * Raises an error and returns false if validation fails.
	 * @param PluginName The proposed plugin name.
	 * @param RelativePluginLocation Parent directory for the new plugin relative to template's default location. 
	 *     This should be empty unless you wish to specify a subdirectory.
	 * @param bPlaceInEngine Use Engine Plugins directory rather than Game Plugins directory location.
	 *     Only some Templates allow placing in Engine. See the TemplateInfo's bCanBePlacedInEngine.
	 *     This should be false unless explicitly requested by the user.
	 * @param TemplateInfo The plugin template to potentially create from.
	 * @return True if the name and location are valid.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static bool ValidateNewPluginNameAndLocation(
		const FString& PluginName,
		const FString& RelativePluginLocation,
		const bool bPlaceInEngine,
		const FPluginTemplateDescriptionToolsetInfo& TemplateInfo);

	/**
	 * Creates a new plugin from a template and loads it into the editor.
	 * Use GetPluginTemplateDescriptions to obtain a valid TemplateInfo.
	 * @param PluginName Name for the new plugin.
	 * @param RelativePluginLocation Parent directory for the new plugin relative to template's default location.
	 *     This should be empty unless you wish to specify a subdirectory.
	 * @param bPlaceInEngine Use Engine Plugins directory rather than Game Plugins directory location.
	 *     Only some Templates allow placing in Engine. See the TemplateInfo's bCanBePlacedInEngine.
	 *     This should be false unless explicitly requested by the user.
	 * @param TemplateInfo The plugin template to create from.
	 * @param Description A description for the new plugin.
	 * @return Created plugin's descriptor filename. Empty and  raises error on failure.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static FString CreatePlugin(
		const FString& PluginName,
		const FString& RelativePluginLocation,
		const bool bPlaceInEngine,
		const FPluginTemplateDescriptionToolsetInfo& TemplateInfo,
		const FString& Description);

	// --- Plugin Management ---

	/**
	 * Checks whether the editor settings permit modifying plugins from the plugin browser.
	 * Raises an error if plugin modification is disabled.
	 * @return True if plugin modification is allowed, false if it is disabled in Editor Settings.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static bool IsPluginModificationAllowed();

	/**
	 * Enables or disables a plugin in the project config. The change takes effect on the next editor restart.
	 * Raises an error if plugin modification is disabled, the plugin does not exist, or the operation fails.
	 * @param PluginName The name of the plugin.
	 * @param bEnabled True to enable, false to disable.
	 * @return True on success, raises error on failure.
	 */
	UFUNCTION(meta=(AICallable), Category = "PluginToolset")
	static bool SetPluginEnabled(const FString& PluginName, bool bEnabled);

private:
	friend class FPluginToolsetSpec;

	/**
	 * Resolves a FPluginTemplateDescriptionToolsetInfo to its underlying FPluginTemplateDescription.
	 * @param PluginTemplateInfo The toolset info to look up.
	 * @return The matching template description, or nullptr if no match was found.
	 */
	static TSharedPtr<FPluginTemplateDescription> FindPluginTemplateDescriptionForToolsetInfo(
		const FPluginTemplateDescriptionToolsetInfo& PluginTemplateInfo);

	static FString GeneratePluginFolderPath(FPluginTemplateDescription& PluginTemplate, bool bPlaceInEngine);

	static bool ValidateNewPluginNameAndLocationInternal(const FString& PluginName, const FString& RelativePluginLocation,
		const bool bPlaceInEngine, FPluginTemplateDescription& PluginTemplate, FString& OutAbsolutePluginLocation);
};
