// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "CoreTypes.h"
#include "CustomBuildSteps.h"
#include "HAL/PlatformCrt.h"
#include "HAL/PlatformMisc.h"
#include "LocalizationDescriptor.h"
#include "Misc/Optional.h"
#include "ModuleDescriptor.h"
#include "Serialization/JsonWriter.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FJsonValue;
class FText;

/**
 * Descriptor for a plugin reference. Contains the information required to enable or disable a plugin for a given platform.
 */
struct FPluginReferenceDescriptor
{
	/** Name of the plugin */
	FString Name;

	/** Whether it should be enabled by default */
	bool bEnabled;

	/** Whether this plugin is optional, and the game should silently ignore it not being present */
	bool bOptional;

	/** Whether this plugin dependency should also activate when the parent plugin is activated by the GameFeaturePlugin system. */
	bool bActivate;

	/** When true, empty SupportedTargetPlatforms and PlatformAllowList are interpreted as 'no platforms' with the expectation that explicit platforms will be added in plugin platform extensions */
	bool bHasExplicitPlatforms;

#if !UE_STRIP_DEPRECATED_PROPERTIES
	/** Description of the plugin for users that do not have it installed. */
	UE_DEPRECATED(6.0, "Use GetDescription and SetDescription instead.")
	FString Description;

	/** URL for this plugin on the marketplace, if the user doesn't have it installed. */
	UE_DEPRECATED(6.0, "Use GetMarketplaceURL and SetMarketplaceURL instead.")
	FString MarketplaceURL;

	/** If enabled, list of platforms for which the plugin should be enabled (or all platforms if blank). */
	UE_DEPRECATED(6.0, "Use GetPlatformAllowList and SetPlatformAllowList instead.")
	TArray<FString> PlatformAllowList;

	/** If enabled, list of platforms for which the plugin should be disabled. */
	UE_DEPRECATED(6.0, "Use GetPlatformDenyList and SetPlatformDenyList instead.")
	TArray<FString> PlatformDenyList;

	/** If enabled, list of target configurations for which the plugin should be enabled (or all target configurations if blank). */
	UE_DEPRECATED(6.0, "Use GetTargetConfigurationAllowList and SetTargetConfigurationAllowList instead.")
	TArray<EBuildConfiguration> TargetConfigurationAllowList;

	/** If enabled, list of target configurations for which the plugin should be disabled. */
	UE_DEPRECATED(6.0, "Use GetTargetConfigurationDenyList and SetTargetConfigurationDenyList instead.")
	TArray<EBuildConfiguration> TargetConfigurationDenyList;

	/** If enabled, list of targets for which the plugin should be enabled (or all targets if blank). */
	UE_DEPRECATED(6.0, "Use GetTargetAllowList and SetTargetAllowList instead.")
	TArray<EBuildTargetType> TargetAllowList;

	/** If enabled, list of targets for which the plugin should be disabled. */
	UE_DEPRECATED(6.0, "Use GetTargetDenyList and SetTargetDenyList instead.")
	TArray<EBuildTargetType> TargetDenyList;

	/** Overrides the loading phase in uplugin so that a plugin can be explicitly loaded for specified targets. */
	UE_DEPRECATED(6.0, "Use GetTargetsToExplicitlyLoad and SetTargetsToExplicitlyLoad instead.")
	TArray<EBuildTargetType> TargetsToExplicitlyLoad;

	/** The list of supported target platforms for this plugin. This field is copied from the plugin descriptor, and supplements the user's allowed/denied platforms. */
	UE_DEPRECATED(6.0, "Use GetSupportedTargetPlatforms and SetSupportedTargetPlatforms instead.")
	TArray<FString> SupportedTargetPlatforms;
#endif // !UE_STRIP_DEPRECATED_PROPERTIES

	/** When set, specifies a specific version of the plugin that this references. */
	TOptional<int32> RequestedVersion;

#if WITH_EDITOR
	/** Cached json for custom data */
	mutable TSharedPtr<FJsonObject> CachedJson;

	/** Additional fields to write */
	TMap<FString, TSharedPtr<FJsonValue>> AdditionalFieldsToWrite;
#endif //if WITH_EDITOR

	/** Constructor */
	PROJECTS_API FPluginReferenceDescriptor(FString InName = TEXT(""), bool bInEnabled = false);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FPluginReferenceDescriptor(const FPluginReferenceDescriptor&) = default;
	FPluginReferenceDescriptor(FPluginReferenceDescriptor&&) = default;
	FPluginReferenceDescriptor& operator=(const FPluginReferenceDescriptor&) = default;
	FPluginReferenceDescriptor& operator=(FPluginReferenceDescriptor&&) = default;
	~FPluginReferenceDescriptor() = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/** Description of the plugin for users that do not have it installed. */
	PROJECTS_API const FString& GetDescription() const;
	PROJECTS_API void SetDescription(FString InDescription);

	/** URL for this plugin on the marketplace, if the user doesn't have it installed. */
	PROJECTS_API const FString& GetMarketplaceURL() const;
	PROJECTS_API void SetMarketplaceURL(FString InMarketplaceURL);

	/** If set, list of platforms for which the plugin should be enabled (or all platforms if blank). */
	PROJECTS_API const TArray<FString>& GetPlatformAllowList() const;
	PROJECTS_API void SetPlatformAllowList(TArray<FString> InPlatformAllowList);

	/** If set, list of platforms for which the plugin should be disabled. */
	PROJECTS_API const TArray<FString>& GetPlatformDenyList() const;
	PROJECTS_API void SetPlatformDenyList(TArray<FString> InPlatformDenyList);

	/** If set, list of target configurations for which the plugin should be enabled (or all target configurations if blank). */
	PROJECTS_API const TArray<EBuildConfiguration>& GetTargetConfigurationAllowList() const;
	PROJECTS_API void SetTargetConfigurationAllowList(TArray<EBuildConfiguration> InTargetConfigurationAllowList);

	/** If set, list of target configurations for which the plugin should be disabled. */
	PROJECTS_API const TArray<EBuildConfiguration>& GetTargetConfigurationDenyList() const;
	PROJECTS_API void SetTargetConfigurationDenyList(TArray<EBuildConfiguration> InTargetConfigurationDenyList);

	/** If set, list of targets for which the plugin should be enabled (or all targets if blank). */
	PROJECTS_API const TArray<EBuildTargetType>& GetTargetAllowList() const;
	PROJECTS_API void SetTargetAllowList(TArray<EBuildTargetType> InTargetAllowList);

	/** If set, list of targets for which the plugin should be disabled. */
	PROJECTS_API const TArray<EBuildTargetType>& GetTargetDenyList() const;
	PROJECTS_API void SetTargetDenyList(TArray<EBuildTargetType> InTargetDenyList);

	/** Targets for which the plugin is explicitly loaded, overriding the loading phase in the uplugin. */
	PROJECTS_API const TArray<EBuildTargetType>& GetTargetsToExplicitlyLoad() const;
	PROJECTS_API void SetTargetsToExplicitlyLoad(TArray<EBuildTargetType> InTargetsToExplicitlyLoad);

	/** Supported target platforms copied from the plugin descriptor. They supplement the user's allowed/denied platforms. */
	PROJECTS_API const TArray<FString>& GetSupportedTargetPlatforms() const;
	PROJECTS_API void SetSupportedTargetPlatforms(TArray<FString> InSupportedTargetPlatforms);

	/** Determines whether the plugin is enabled for the given platform */
	PROJECTS_API bool IsEnabledForPlatform(const FString& Platform) const;

	/** Determines whether the plugin is enabled for the given target configuration */
	PROJECTS_API bool IsEnabledForTargetConfiguration(EBuildConfiguration Configuration) const;

	/** Determines whether the plugin is enabled for the given target */
	PROJECTS_API bool IsEnabledForTarget(EBuildTargetType TargetType) const;

	/** Determines if the referenced plugin is supported for the given platform */
	PROJECTS_API bool IsSupportedTargetPlatform(const FString& Platform) const;

	/** Reads the descriptor from the given JSON object */
	PROJECTS_API bool Read(const TSharedRef<FJsonObject>& Object, FText* OutFailReason = nullptr);

	UE_DEPRECATED(5.1, "Use Read(const TSharedRef<FJsonObject>&) instead.")
	PROJECTS_API bool Read(const FJsonObject& Object, FText* OutFailReason = nullptr, TSharedPtr<FJsonObject> ObjectPtr = nullptr);

	UE_DEPRECATED(5.1, "Use Read(const TSharedRef<FJsonObject>&) instead.")
	PROJECTS_API bool Read(const FJsonObject& Object, FText& OutFailReason, TSharedPtr<FJsonObject> ObjectPtr = nullptr);

	/** Reads an array of modules from the given JSON object */
	static PROJECTS_API bool ReadArray(const FJsonObject& Object, const TCHAR* Name, TArray<FPluginReferenceDescriptor>& OutModules, FText* OutFailReason = nullptr);

	/** Reads an array of modules from the given JSON object */
	static PROJECTS_API bool ReadArray(const FJsonObject& Object, const TCHAR* Name, TArray<FPluginReferenceDescriptor>& OutModules, FText& OutFailReason);

	/** Writes a descriptor to JSON */
	PROJECTS_API void Write(TJsonWriter<>& Writer) const;
	
	/** Updates the given json object with values in this descriptor */
	PROJECTS_API void UpdateJson(FJsonObject& JsonObject) const;

	/** Writes an array of plugin references to JSON */
	static PROJECTS_API void WriteArray(TJsonWriter<>& Writer, const TCHAR* ArrayName, const TArray<FPluginReferenceDescriptor>& Plugins);

	/** Updates an array of plugin references in the specified JSON field (indexed by plugin name) */
	static PROJECTS_API void UpdateArray(FJsonObject& JsonObject, const TCHAR* ArrayName, const TArray<FPluginReferenceDescriptor>& Plugins);

#if WITH_EDITOR
	/** Gets the string value for a given key by first looking into AdditionalFieldsToWrite and then CachedJson */
	PROJECTS_API bool GetAdditionalStringField(const FString& Key, FString& OutValue) const;
#endif //if WITH_EDITOR

#if UE_STRIP_DEPRECATED_PROPERTIES
private:
	/** Storage for the fields most references leave empty */
	struct FOptionalFields;

	/** Null until one of the optional fields is set to a non-empty value */
	TPimplPtr<FOptionalFields, EPimplPtrMode::DeepCopy> OptionalFields;
#endif // UE_STRIP_DEPRECATED_PROPERTIES
};
