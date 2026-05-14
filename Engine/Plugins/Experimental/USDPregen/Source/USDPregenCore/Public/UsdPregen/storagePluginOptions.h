// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if USE_USD_SDK

#include "UsdPregen/pregen.h"

#include "UsdIncludesStart.h"
#include "UsdIncludesEnd.h"

#include <string>

#define PREGEN_API USDPREGENCORE_API

PREGEN_NAMESPACE_OPEN_SCOPE

/// \struct StoragePluginOptions
///
/// Options forwarded to a storage plugin at construction time, via
/// StoragePluginRegistry::Create. Each plugin interprets fields it
/// understands and ignores the rest. Empty fields mean "use the
/// plugin's own default".
///
/// Example:
///     StoragePluginOptions options;
///     options.pluginName = "builtin_json";
///     options.manifestDir = "/tmp/manifests";
///     options.packageSubPathTemplate
///         = "assets/${DEFINITION_NAME}/${PERMUTATION_ID}";
///     auto storage = StoragePluginRegistry::GetInstance().Create(options);
struct StoragePluginOptions
{
	/// Name of the storage plugin to use. An empty string will use the
	/// built-in JSON plugin ("builtin_json"). The registry looks the
	/// name up in its factory map to construct the right plugin
	/// implementation.
	std::string pluginName;

	/// Directory where manifest files should be written.
	///
	/// Used by DefaultStoragePlugin (filesystem-backed JSON storage).
	/// UObject-backed plugins ignore this since their manifests are
	/// UAssets, not files on disk.
	///
	/// Empty => plugin default (DefaultStoragePlugin falls back to the
	/// USDPREGEN_DEFAULT_STORAGE_DIR environment variable, and then to
	/// "<HOME>/UE_UsdPregen_Manifests").
	std::string manifestDir;

	/// Template used by GetPackageSubPathForUAsset to build the
	/// content-browser sub-path for generated UAssets.
	///
	/// Recognized ${PLACEHOLDER} substitutions are documented on
	/// StorageInterface::ResolvePackageSubPathTemplate.
	///
	/// Example: "assets/${DEFINITION_NAME}/${PERMUTATION_ID}" produces
	/// "assets/tree_02/2559017893".
	///
	/// Empty => plugin default
	/// (StorageInterface::DefaultPackageSubPathTemplate).
	std::string packageSubPathTemplate;

	PREGEN_API bool operator==(const StoragePluginOptions& rhs) const;

	PREGEN_API bool operator!=(const StoragePluginOptions& rhs) const;

	PREGEN_API std::string DumpToString() const;
};

PREGEN_NAMESPACE_CLOSE_SCOPE

#undef PREGEN_API

#endif // USE_USD_SDK
