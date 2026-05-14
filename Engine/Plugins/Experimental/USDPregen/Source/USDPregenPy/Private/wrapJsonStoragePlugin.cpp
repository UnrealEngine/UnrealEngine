// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/jsonStoragePlugin.h"

#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"
#include "UsdPregen/storageOptions.h"
#include "UsdPregen/target.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "UsdIncludesEnd.h"

#include <memory>
#include <string>

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapJsonStoragePlugin()
{
	using This = JsonStoragePlugin;

	class_<This, JsonStoragePluginRefPtr, bases<StorageInterface>, noncopyable>
		("JsonStoragePlugin", init<const StorageOptions&>(
		 (arg("options") = StorageOptions{})))

		.def("LoadManifestPayload", &This::LoadManifestPayload,
			(arg("targetUid")))

		.def("StoreManifestPayload", &This::StoreManifestPayload,
			(arg("targetUid"),
			 arg("payload")))

		.def("PersistManifestPayload", &This::PersistManifestPayload,
			(arg("targetUid")))

		.def("SerializeManifest", &This::SerializeManifest,
			(arg("manifest")))

		.def("DeserializeManifestPayload", &This::DeserializeManifestPayload,
			(arg("payload")))

		.def("GetPathForManifest", &This::GetPathForManifest,
			(arg("targetUid")))
	;
}

#endif // USE_USD_SDK
