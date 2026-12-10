// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/LocKeyFuncs.h"
#include "LocalizationConfigFileGenerator.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Config files written just before a gather and deleted after, so an auto-policy plugin's only localization
 * setup is the entry in its .uplugin. Tracks what it created so clean-up removes nothing a user wrote. */
class FGeneratedConfigFiles
{
public:
	/** Deletes anything still outstanding, so a job that fails part-way does not leave files behind. */
	UE_API ~FGeneratedConfigFiles();

	FGeneratedConfigFiles() = default;
	FGeneratedConfigFiles(const FGeneratedConfigFiles&) = delete;
	FGeneratedConfigFiles& operator=(const FGeneratedConfigFiles&) = delete;

	/** Writes the config files for every auto-policy target of the named plugins. A target with a config on disk
	 * keeps it - that file is the user's. Templates, when given, replace the built-in defaults. Returns false,
	 * having logged, if any target failed; files already written stay tracked so clean-up removes them. */
	UE_API bool GenerateForPlugins(
		const FString& ProjectRoot,
		const FString& ProjectDirectory,
		const TSet<FString, FLocKeySetFuncs>& PluginNames,
		const TArray<FLocalizationConfigFile>& TemplateFiles);

	/** Deletes every file and directory this created, in that order. Safe to call more than once. */
	UE_API void CleanUp();

	/** Hands over ownership, for a caller asked to leave the generated files on disk for inspection. */
	void Release()
	{
		GeneratedFiles.Reset();
		GeneratedDirectories.Reset();
	}

	const TArray<FString>& GetGeneratedFiles() const
	{
		return GeneratedFiles;
	}

private:
	TArray<FString> GeneratedFiles;
	TArray<FString> GeneratedDirectories;
};

}

#undef UE_API
