// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UserGeneratedContentLocalization.h"

#define UE_API LOCALIZATIONPIPELINE_API

class FLocFileSCCNotifies;
class FText;
class IPlugin;

/**
 * The part of UGC localization that writes source localization data and plugin descriptors, which may be under source control.
 * @see UserGeneratedContentLocalization.h for the part that finds, loads and compiles the data.
 */
namespace UserGeneratedContentLocalization
{

enum class EMergeLocalizationMode : uint8
{
	/**
	 * Only merge untranslated strings
	 */
	Untranslated,

	/**
	 * Merge all strings, even if they have an existing translation
	 * @note This will overwrite any existing translation data
	 */
	All,
};

struct FExportLocalizationOptions
{
	/** Common export options for all plugins */
	FUserGeneratedContentLocalizationDescriptor UGCLocDescriptor;

	/** Optional mapping of plugin names to collection names (to act as a filter for their asset gather step) */
	TMap<FString, FString> PluginNameToCollectionNameFilter;

	/** True to gather localization from source code (if a plugin has a Config or Source folder) */
	bool bGatherSource = true;

	/** True to gather localization from assets */
	bool bGatherAssets = true;

	/** True to gather localization from Verse */
	bool bGatherVerse = true;

	/** True to compile Verse prior to gathering localization from it. This may be set to false if you're gathering in-process and have already compiled Verse */
	bool bCompileVerse = true;

	/** True to update the plugin descriptors (if needed) so that they contain the exported localization target */
	bool bUpdatePluginDescriptor = true;

	/** True to automatically clean-up any scratch data created during the localization export */
	bool bAutoCleanup = true;

	/** The category to use for the exported localization target (only used when bUpdatePluginDescriptor is true) */
	ELocalizedTextSourceCategory LocalizationCategory = ELocalizedTextSourceCategory::Game;

	/** An optional copyright notice to insert into the exported files */
	FString CopyrightNotice;

	/** An optional override for the root directory that we import/export the localization target data to, generating a sub-folder for each target exported (@see GetLocalizationTargetName, @see GetLocalizationTargetDirectory) */
	FString LocalizationTargetRootDirectoryOverride;

	/** If set, merge any existing plugin localization data with the data copied from LocalizationTargetRootDirectoryOverride (in the export scratch directory) prior to running the export */
	TOptional<EMergeLocalizationMode> MergeProjectDataWithRootDirectoryOverrideData;
};

#if WITH_EDITOR

/**
 * Utility to set the name of the UGC localization target that will be used by the given plugin.
 */
UE_API bool SetLocalizationTargetName(const TSharedRef<IPlugin>& Plugin, const FString& LocalizationTargetName, bool bUseSourceControl, FText& OutFailReason);

#endif // WITH_EDITOR

/**
 * Create a loc file notifies helper that will use source control if currently enabled.
 */
UE_API FLocFileSCCNotifies CreateLocFileNotifies(const bool bUseSourceControl = true);

/**
 * Export UGC localization for the given plugins.
 *
 * @param Plugins				The list of plugins to export.
 * @param ExportOptions			Options controlling how to export the localization data.
 * @param CommandletExecutor	Callback used to actually execute the gather commandlet:
 *									This should execute an editor with `-run=GatherText -config="..."`, where the config argument is the first argument passed to this callback.
 *									The second argument should be filled with the raw log output from running the commandlet process.
 *									The return value is the exit code of the commandlet process (where zero means success).
 */
UE_API bool ExportLocalization(TArrayView<const TSharedRef<IPlugin>> Plugins, const FExportLocalizationOptions& ExportOptions, TFunctionRef<int32(const FString&, FString&)> CommandletExecutor);

/**
 * Merge the PO file data of two UGC localization targets together, so that any PO entries with translations from source are present in dest. Whether the translation from source is actually applied to dest depends on the MergeMode.
 * @note Dest does not have to currently exist prior to the merge.
 * @note Exported for tests: ExportLocalization is the only other caller.
 *
 * @param SourceLocalizationTargetName		The name of the source localization target (@see GetLocalizationTargetName).
 * @param SourceLocalizationTargetDirectory	The directory of the source localization target (@see GetLocalizationTargetDirectory).
 * @param DestLocalizationTargetName		The name of the dest localization target (@see GetLocalizationTargetName).
 * @param DestLocalizationTargetDirectory	The directory of the dest localization target (@see GetLocalizationTargetDirectory).
 * @param MergeMode							When should an existing translation from source be applied to dest?
 * @param bOnlyIfSourceFileNewer			True if we should only merge from source -> dest if the source file is newer than the dest file.
 * @param bUseSourceControl					Pass false as an optimization if you knew for certain that DestLocalizationTargetDirectory is outside of source control, otherwise pass true.
 */
UE_API bool MergeLocalization(const FString& SourceLocalizationTargetName, const FString& SourceLocalizationTargetDirectory, const FString& DestLocalizationTargetName, const FString& DestLocalizationTargetDirectory, const EMergeLocalizationMode MergeMode, const bool bOnlyIfSourceFileNewer, const bool bUseSourceControl = true);

/**
 * Cleanup UGC localization that is no longer relevant based on the given descriptor.
 *
 * @param PluginsToClean		The list of plugins to cleanup.
 * @param PluginsToRemove		The list of plugins to remove any localization data for, regardless of the UGC localization descriptor.
 * @param DefaultDescriptor		The default UGC localization descriptor to filter existing UGC localization data against (things that don't pass the filter will be cleaned).
 * @param bSilent				True to silently delete localization data that doesn't pass the filter, or false to confirm with the user (via a dialog).
 */
UE_API void CleanupLocalization(TArrayView<const TSharedRef<IPlugin>> PluginsToClean, TArrayView<const TSharedRef<IPlugin>> PluginsToRemove, const FUserGeneratedContentLocalizationDescriptor& DefaultDescriptor, const bool bSilent = false);

}

#undef UE_API
