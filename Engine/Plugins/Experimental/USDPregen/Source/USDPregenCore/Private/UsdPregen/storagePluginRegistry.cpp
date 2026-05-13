// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storagePluginRegistry.h"

#include "UsdPregen/defaultStoragePlugin.h"
#include "UsdPregen/storageInterface.h"

#include "UsdIncludesStart.h"
#include "pxr/base/arch/defines.h"
#include "pxr/base/arch/env.h"
#include "pxr/base/tf/diagnostic.h"
#include "pxr/base/tf/instantiateSingleton.h"
#include "pxr/base/tf/pathUtils.h"
#include "pxr/base/tf/registryManager.h"
#include "pxr/base/tf/singleton.h"
#include "pxr/base/tf/staticTokens.h"
#include "pxr/base/tf/stringUtils.h"
#include "UsdIncludesEnd.h"

#include <string>

#define PREGEN_ENABLE_DEBUG_MACROS
#include "debugMacros.h"

PXR_NAMESPACE_USING_DIRECTIVE // for TF macros

// clang-format off
TF_DEFINE_PRIVATE_TOKENS(
	_tokens,
	(builtin)
	((builtinJson, "builtin_json"))
	((manifestDirName, "UE_UsdPregen_Manifests"))
);
// clang-format on

PREGEN_NAMESPACE_USING_DIRECTIVE

TF_INSTANTIATE_SINGLETON(StoragePluginRegistry);

PREGEN_NAMESPACE_OPEN_SCOPE

namespace
{
	bool _IsReservedPluginName(const std::string& inName)
	{
		return pxr::TfStringStartsWith(inName, _tokens->builtin);
	}

	std::string _GetHomeDirectory()
	{
#if defined(ARCH_OS_WINDOWS)
		return pxr::ArchGetEnv("USERPROFILE");
#else
		return pxr::ArchGetEnv("HOME");
#endif
	}
}

StoragePluginRegistry::StoragePluginRegistry()
{
	// TODO: this is temporary, for convenience, so that the built-in json plugin is easily
	// available. Eventually we'll need a way to configure the manifest directory, most
	// likely from a plugInfo file.

	const std::string homeDir = _GetHomeDirectory();

	if (homeDir.empty())
	{
		TF_WARN(
			"Failed to register reserved built-in storage plugin '%s' - "
			"user home directory could not be determined."
			, _tokens->builtinJson.GetText()
		);
		return;
	}

	const std::string manifestDir
		= pxr::TfNormPath(pxr::TfStringCatPaths(homeDir, _tokens->manifestDirName));

	const bool inserted = _registry.emplace(_tokens->builtinJson, [manifestDir]() -> StorageInterface*
		{
			return new DefaultStoragePlugin(manifestDir);
		}
	).second;

	if (!inserted)
	{
		TF_WARN("Failed to register built-in storage plugin '%s'", _tokens->builtinJson.GetText());
	}
}

// virtual
bool
StoragePluginRegistry::RegisterFactory(const std::string& pluginName, FactoryFn fn)
{
	if (pluginName.empty() || !fn)
	{
		TF_WARN("Failed to register factory with invalid name and/or callback");
		return false;
	}

	if (_IsReservedPluginName(pluginName))
	{
		TF_WARN(
			"Failed to register storage plugin (%s): '%s' is a reserved prefix."
			, pluginName.c_str()
			, _tokens->builtin.GetText()
		);
		return false;
	}

	DEBUG_REGISTRY(
		"Registering storage plugin (%s)\n"
		, pluginName.c_str()
	);

	auto [itr, inserted] = _registry.emplace(pluginName, fn);
	return inserted;
}

StorageInterfaceRefPtr
StoragePluginRegistry::Create(const std::string& pluginName) const
{
	pxr::TfRegistryManager::GetInstance().SubscribeTo<StoragePluginRegistry>();

	auto itr = _registry.find(pluginName);
	if (itr == _registry.end() || itr->second == nullptr)
	{
		TF_WARN(
			"Failed to find a valid factory function for requested "
			"pregen storage plugin (%s)\n"
			, pluginName.c_str()
		);

		return nullptr;
	}

	DEBUG_REGISTRY(
		"Creating storage plugin instance (%s)\n"
		, pluginName.c_str()
	);

	return StorageInterfaceRefPtr(itr->second());
}

// static
StoragePluginRegistry& StoragePluginRegistry::GetInstance()
{
	return TfSingleton<StoragePluginRegistry>::GetInstance();
}

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK