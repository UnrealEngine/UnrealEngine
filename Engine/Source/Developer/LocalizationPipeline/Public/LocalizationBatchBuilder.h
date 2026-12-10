// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/LocKeyFuncs.h"
#include "LocalizationProjectInfo.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** What to build localization batches for. */
struct FBatchRequest
{
	/** Absolute path the project directory below is relative to. */
	FString ProjectRoot;

	/** The project being localized, relative to ProjectRoot. Empty when localizing the engine itself. */
	FString ProjectDirectory;

	/** The project's name, matching its .uproject. Empty when localizing the engine itself. */
	FString ProjectName;

	/** Targets to localize from the project's own Config/Localization. */
	TArray<FString> ProjectNames;

	/** Also localize the targets each platform extension declares. */
	bool bIncludePlatforms = false;

	/** Also localize the targets each plugin declares. */
	bool bIncludePlugins = false;

	/** Plugins to localize, by name, matched case-sensitively as UAT does. Empty means every plugin that is not excluded. */
	TArray<FString> IncludePlugins;

	/** Plugins never to localize, by name, matched case-sensitively. Takes precedence over IncludePlugins. */
	TArray<FString> ExcludePlugins;
};

/** The batches to run, and what the plugin scan concluded about the plugins it was pointed at. */
struct FBatchResult
{
	TArray<FLocalizationBatch> Batches;

	/** Plugins that contributed a batch, which are the ones whose config files may need generating. Case-sensitive, as
	 * plugin names are matched everywhere here. */
	TSet<FString, FLocKeySetFuncs> PluginsAdded;

	/** Plugins that were asked for but have nothing to localize, kept apart so a caller does not load them for nothing. */
	TSet<FString, FLocKeySetFuncs> AdditionalPluginsToExclude;

	/** False when a plugin descriptor could not be read, which UAT stops the run for: a plugin missing from the batches
	 * would have its translations silently left out. */
	bool bSucceeded = true;
};

/** Works out the batches a request covers. The project, each platform extension and each plugin are separate
 * batches, because each keeps its config and content under a root of its own. */
UE_API FBatchResult BuildLocalizationBatches(const FBatchRequest& Request);

/** Names of the plugins under a directory, and under the same path in PluginRoot's extension directories, resolving a
 * directory-shaped include or exclude to plugin names as UAT does. Both paths are absolute; a PluginDirectory outside
 * PluginRoot, or one that does not exist, yields nothing, even where an extension directory has that path, as in UAT. */
UE_API TSet<FString> GetPluginNamesUnderDirectory(const FString& PluginDirectory, const FString& PluginRoot);

}

#undef UE_API
