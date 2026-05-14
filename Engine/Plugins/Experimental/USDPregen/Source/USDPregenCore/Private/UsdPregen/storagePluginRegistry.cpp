// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storagePluginRegistry.h"

#include "UsdPregen/defaultStoragePlugin.h"
#include "UsdPregen/storageInterface.h"
#include "UsdPregen/storagePluginOptions.h"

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
}

StoragePluginRegistry::StoragePluginRegistry()
{
	const bool inserted = _registry.emplace(_tokens->builtinJson,
		[](const StoragePluginOptions& options) -> StorageInterface*
		{
			return new DefaultStoragePlugin(options);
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
StoragePluginRegistry::Create(const StoragePluginOptions& options) const
{
	pxr::TfRegistryManager::GetInstance().SubscribeTo<StoragePluginRegistry>();

	const std::string& effectivePluginName = options.pluginName.empty()
		? _tokens->builtinJson.GetString()
		: options.pluginName;

	auto itr = _registry.find(effectivePluginName);
	if (itr == _registry.end() || itr->second == nullptr)
	{
		TF_WARN(
			"Failed to find a valid factory function for requested "
			"pregen storage plugin (%s)\n"
			, effectivePluginName.c_str()
		);

		return nullptr;
	}

	DEBUG_REGISTRY(
		"Creating storage plugin instance (%s)\n"
		, effectivePluginName.c_str()
	);

	return StorageInterfaceRefPtr(itr->second(options));
}

// static
StoragePluginRegistry& StoragePluginRegistry::GetInstance()
{
	return TfSingleton<StoragePluginRegistry>::GetInstance();
}

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK