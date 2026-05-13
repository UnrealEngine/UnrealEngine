// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/assetDefinitionRegistry.h"

#include "UsdPregen/extAssetDefinition.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/diagnostic.h"
#include "pxr/base/tf/hash.h"
#include "pxr/base/tf/instantiateSingleton.h"
#include "pxr/base/tf/singleton.h"
#include "pxr/base/tf/token.h"
#include "UsdIncludesEnd.h"

#include <mutex>
#include <string>
#include <sstream>

#define PREGEN_ENABLE_DEBUG_MACROS
#include "debugMacros.h"

PXR_NAMESPACE_USING_DIRECTIVE // for TF macros

PREGEN_NAMESPACE_USING_DIRECTIVE

TF_INSTANTIATE_SINGLETON(AssetDefinitionRegistry);

PREGEN_NAMESPACE_OPEN_SCOPE

namespace
{

/// Converts a string identifier into the registry key.
pxr::TfToken
_MakeRegistryKey(const std::string& baseKey)
{
	return pxr::TfToken(baseKey);
}

/// Compares two definitions with the same identifier.
///
/// Returns the definition that should be used by the registry.
const ExtAssetDefinition*
_ResolveDefinitionConflict(
	const ExtAssetDefinition& newDefn,
	const ExtAssetDefinition& existingDefn)
{
	if (ExtAssetDefinition::HasSameFields(newDefn, existingDefn))
	{
		return &existingDefn;
	}

	std::ostringstream msg;

	msg <<
		"New asset definition with (uid='" << newDefn.GetUniqueId() << "') has"
		" one or more fields that conflict with an existing definition with the"
		" same unique id. The new definition will not be added to the registry "
		" and the existing will be used instead.\n"
		" The conflicting fields are:\n";

	auto _CompareField = [&msg, &newDefn, &existingDefn]
		(auto&& getter, const char* label)
	{
		const auto& a = (newDefn.*getter)();
		const auto& b = (existingDefn.*getter)();
		if (a != b)
		{
			msg << " - " << label << ": "
				<< "'" << a << "' (new) vs "
				<< "'" << b << "' (existing)\n";
		}
	};

	auto _CompareIdentifier = [&msg, &newDefn, &existingDefn]
		(auto&& getter, const char* label)
	{
		const pxr::SdfAssetPath& a = (newDefn.*getter)();
		const pxr::SdfAssetPath& b = (existingDefn.*getter)();
		if (a.GetAuthoredPath() != b.GetAuthoredPath())
		{
			msg << " - " << label << " (authored path): "
				<< a.GetAuthoredPath() << " (new) vs "
				<< b.GetAuthoredPath() << " (existing)\n";
		}
	};

	auto _CompareMetadata = [&msg, &newDefn, &existingDefn]() {
		static const pxr::VtDictionary empty;
		auto a = newDefn.GetMetadata();
		auto b = existingDefn.GetMetadata();
		const pxr::VtDictionary& da = a ? *a : empty;
		const pxr::VtDictionary& db = b ? *b : empty;
		if (da == db)
		{
			return;
		}

		msg << "- metadata: " << da << " (new) vs " << db << " (existing)\n";
	};

	_CompareField(&ExtAssetDefinition::GetName, "name");
	_CompareField(&ExtAssetDefinition::GetVersion, "version");
	_CompareIdentifier(&ExtAssetDefinition::GetIdentifier, "identifier");
	_CompareMetadata();

	TF_WARN("%s", msg.str().c_str());

	return nullptr;
}

} // anonymous namspace

// static
AssetDefinitionRegistry& AssetDefinitionRegistry::GetInstance()
{
	return pxr::TfSingleton<AssetDefinitionRegistry>::GetInstance();
}

const ExtAssetDefinition*
AssetDefinitionRegistry::AddDefinition(const ExtAssetDefinition& defn)
{
	if (std::string errorMsg; !defn.IsValid(&errorMsg))
	{
		TF_WARN(
			 "New asset definition (uid='%s') is invalid and cannot"
			 " be added to the registry - %s."
			, defn.GetUniqueId().c_str()
			, errorMsg.c_str()
		);

		return nullptr;
	}

	const pxr::TfToken key = _MakeRegistryKey(defn.GetUniqueId());

	std::lock_guard<std::mutex> lock(_mutex);

	auto [itr, inserted] = _entries.try_emplace(
		key, std::make_unique<ExtAssetDefinition>(defn));

	if (inserted)
	{
		return itr->second.get();
	}
	else
	{
		return _ResolveDefinitionConflict(defn, *itr->second.get());
	}
}

const ExtAssetDefinition*
AssetDefinitionRegistry::GetDefinition(const std::string& uniqueId) const
{
	const TfToken key = _MakeRegistryKey(uniqueId);

	std::lock_guard<std::mutex> lock(_mutex);

	auto itr = _entries.find(key);
	if (itr != _entries.end())
	{
		return itr->second.get();
	}

	return nullptr;
}

std::vector<const ExtAssetDefinition*>
AssetDefinitionRegistry::GetAllDefinitions() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	std::vector<const ExtAssetDefinition*> values;
	values.reserve(_entries.size());

	for (const auto& [key, ptr] : _entries) {
		values.push_back(ptr.get());
	}

	return values;
}

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK
