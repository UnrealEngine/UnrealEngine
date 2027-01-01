// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "LocalizationConfigurationScript.h"

#define UE_API LOCALIZATIONPIPELINE_API

class ULocalizationTarget;

/** Struct containing util functions for getting/setting the SCC settings for the localization dashboard */
struct FLocalizationSourceControlSettings
{
public:
	/** Checks to see whether source control is available based upon the current editor SCC settings. */
	static UE_API bool IsSourceControlAvailable();

	/** Check to see whether we should use SCC when running the localization commandlets. This should be used to optionally pass "-EnableSCC" to the commandlet. */
	static UE_API bool IsSourceControlEnabled();

	/** Check to see whether we should automatically submit changed files after running the commandlet. This should be used to optionally pass "-DisableSCCSubmit" to the commandlet. */
	static UE_API bool IsSourceControlAutoSubmitEnabled();

	/** Set whether we should use SCC when running the localization commandlets. */
	static UE_API void SetSourceControlEnabled(const bool bIsEnabled);

	/** Set whether we should automatically submit changed files after running the commandlet. */
	static UE_API void SetSourceControlAutoSubmitEnabled(const bool bIsEnabled);

private:
	static const FString LocalizationSourceControlSettingsCategoryName;
	static const FString SourceControlEnabledSettingName;
	static const FString SourceControlAutoSubmitEnabledSettingName;
};

/** Changes the files of a localization target on disk, and in source control when that is available. */
struct FLocalizationTargetSourceControl
{
	/** Renames the target and its data files, and replaces its config files. Returns false if any file could not be changed. */
	static UE_API bool RenameTargetAndFiles(ULocalizationTarget& Target, const FString& NewName);

	/** Deletes the data files of one culture, or all data and config files of the target when Culture is null. Returns false if any file could not be deleted. */
	static UE_API bool DeleteFiles(const ULocalizationTarget& Target, const FString* Culture = nullptr);

	/** Writes the config file if its contents changed, checking it out or adding it first. Returns false if it could not be written. */
	static UE_API bool WriteConfigFile(const FString& ConfigFilename, FLocalizationConfigurationScript ConfigScript);

	/** Writes every config file of the target. @see WriteConfigFile */
	static UE_API void WriteAllConfigFiles(const ULocalizationTarget& Target);
};

#undef UE_API
