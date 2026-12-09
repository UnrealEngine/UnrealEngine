// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Logging/TokenizedMessage.h"

class IPlugin;
class UPackage;

DECLARE_LOG_CATEGORY_EXTERN(LogPluginLocalizationTools, Log, All);

namespace UE::PluginLocalizationUtils
{
	extern TAutoConsoleVariable<bool> CVarPluginLocalization;

	struct FLogMessage
	{
		EMessageSeverity::Type Severity = EMessageSeverity::Info;
		FText Message;
	};

	FLogMessage MakeLogMessage(const FText& Msg, EMessageSeverity::Type Severity = EMessageSeverity::Info);

	/**
	 * True if the package contains text that the localization gatherer would pick up.
	 * Uses the PKG_RequiresLocalizationGather flag written at save time. Dirty packages
	 * (or all packages when bDeepScan is set) also get a property scan, since the flag
	 * is stale until the package is saved.
	 */
	bool PackageHasLocalizableText(const UPackage* Package);

	/** Get tne mount point name relevant to the package identified with the name */
	const FName FindPackageMountPointName(FStringView PackageName);

	/** Finds the plugin whose content mount point contains the package, or null (e.g. /Game, /Script). */
	TSharedPtr<IPlugin> FindOwningPlugin(const FString MountPointString);

	/** Find all valid localization targets for the selected plugin (excluding the plugin itself) **/
	TArray<FString> FindValidLocalizationTargets(const IPlugin& Plugin);

	/** Only the owning plugin's own descriptor is checked - not the project or parent plugins. */
	bool PluginHasLocalizationTargets(const IPlugin& Plugin);

	/** Verify if the Plugin needs to be checked, eg. Engine plugins are skipped unless bIncludeEnginePlugins is set, etc. */
	bool ShouldCheckPlugin(const IPlugin& Plugin);

	bool IsGameFeaturePlugin(const IPlugin& Plugin);

	/**
	 * Whether the plugin's .uplugin may be edited from this editor. Engine plugins can't be edited in an
	 * installed engine, marketplace/Fab plugins (bInstalled) never, and in an installed project only mods and project.
	 * Mirrors the Plugin Browser's rules.
	 */
	bool CanEditPluginDescriptor(const IPlugin& Plugin, FText* OutReason = nullptr);
	bool EditPluginDescriptor(const TSharedPtr<IPlugin> Plugin, FText& OutError, bool bShowNotification = false);

	bool AddModularLocalizationTarget(TSharedPtr<IPlugin> Plugin, FText& OutError, bool bShowNotification = false);

	FText MakeMissingTargetsMessage(const FString PluginName);

	enum class EPrepareForEditResult { Ready, NeedsMakeWritable, Failed };

	EPrepareForEditResult PrepareFileForEdit(const FString& File, FText& OutError);

	/**
	* Check if any paths in UPluginLocalizationToolsSettings::ForceLocalizationRootPaths are the root for the tested plugin.
	* Only plugins under those paths (or all plugins when there are no paths) are flagged as required to have a localization target.
	* Note: UPluginLocalizationToolsSettings::ForceLocalizationRootPaths paths should be full paths under the project, including the leading slash;
	*    ex. +ForceLocalizationRootPaths="/PLugins/GameFeatures" or +ForceLocalizationRootPaths="/PLugins/Foo"
	*/
	bool IsRequiredLocalizationTarget(const IPlugin& Plugin);
	void ShowNotification(const FText& Text, bool bSuccess);

	void LogChangeMessages(const TArray<FLogMessage>& Messages);
}
