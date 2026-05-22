// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storagePlugin.h"

#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/pyFunction.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/make_constructor.hpp"
#include "UsdIncludesEnd.h"

#include <memory>
#include <string>
#include <vector>

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

namespace {

class StoragePluginWrap : public StoragePlugin, public wrapper<StoragePlugin>
{
public:

	ManifestLoadResult
	LoadManifestPayload(const TargetUid& targetUid) override
	{
		return this->get_override("LoadManifestPayload")(targetUid);
	}

	ManifestSaveResult
	StoreManifestPayload(const TargetUid& targetUid,
		const ManifestPayload& payload) override
	{
		return this->get_override("StoreManifestPayload")(targetUid, payload);
	}

	ManifestSaveResult
	PersistManifestPayload(const TargetUid& targetUid) override
	{
		// Optional override as unlike the other methods this already has a
		// base implementation on the StoragePlugin
		if (override f = this->get_override("PersistManifestPayload"))
		{
			return f(targetUid);
		}
		return StoragePlugin::PersistManifestPayload(targetUid);
	}

	ManifestSaveResult
	DefaultPersistManifestPayload(const TargetUid& targetUid)
	{
		return StoragePlugin::PersistManifestPayload(targetUid);
	}

	ManifestPayload
	SerializeManifest(const Manifest& manifest) override
	{
		return this->get_override("SerializeManifest")(manifest);
	}

	Manifest
	DeserializeManifestPayload(const ManifestPayload& payload) override
	{
		return this->get_override("DeserializeManifestPayload")(payload);
	}

	std::string
	GetPathForManifest(const TargetUid& targetUid) override
	{
		return this->get_override("GetPathForManifest")(targetUid);
	}
};

} // anonymous namespace


void wrapStoragePlugin()
{
	class_<StoragePluginWrap, StoragePluginRefPtr, noncopyable>
		("StoragePlugin", no_init)

		.def("LoadManifestPayload",
			pure_virtual(&StoragePlugin::LoadManifestPayload),
			(arg("targetUid")))

		.def("StoreManifestPayload",
			pure_virtual(&StoragePlugin::StoreManifestPayload),
			(arg("targetUid"),
			 arg("payload")))

		.def("PersistManifestPayload",
			&StoragePlugin::PersistManifestPayload,
			&StoragePluginWrap::DefaultPersistManifestPayload,
			(arg("targetUid")))

		.def("SerializeManifest",
			pure_virtual(&StoragePlugin::SerializeManifest),
			(arg("manifest")))

		.def("DeserializeManifestPayload",
			pure_virtual(&StoragePlugin::DeserializeManifestPayload),
			(arg("payload")))

		.def("GetPathForManifest",
			pure_virtual(&StoragePlugin::GetPathForManifest),
			(arg("targetUid")))
	;
}

#endif // USE_USD_SDK
