// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/defaultStoragePlugin.h"

#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"
#include "UsdPregen/storagePluginOptions.h"
#include "UsdPregen/target.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "UsdIncludesEnd.h"

#include <memory>
#include <string>

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapDefaultStoragePlugin()
{
	using This = DefaultStoragePlugin;

	class_<This, DefaultStoragePluginRefPtr, bases<StorageInterface>, noncopyable>
		("DefaultStoragePlugin", init<const StoragePluginOptions&>(
		 (arg("options") = StoragePluginOptions{})))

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
