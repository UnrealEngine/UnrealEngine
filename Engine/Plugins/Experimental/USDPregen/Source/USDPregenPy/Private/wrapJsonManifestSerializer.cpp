// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/jsonManifestSerializer.h"
#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/base/tf/stringUtils.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapJsonManifestSerializer()
{
	using This = JsonManifestSerializer;

	class_<This, bases<ManifestSerializer>>
		("JsonManifestSerializer", init<>())

		.def("Serialize", +[](const This& serializer,
							 const Manifest& manifest,
							 ManifestPayload& payload) {
				return serializer.Serialize(manifest, payload);
			})
		.def("Deserialize", +[](const This& serializer,
								const ManifestPayload& payload) {
				return serializer.Deserialize(payload);
			})
		.def("GetSchemaName", +[]() {
				return This::GetSchemaName();
			})
		.staticmethod("GetSchemaName")
		.def("GetSchemaVersion", +[]() {
				return This::GetSchemaVersion();
			})
		.staticmethod("GetSchemaVersion")
		.def("Encoding", +[]() {
				return This::Encoding();
			})
		.staticmethod("Encoding")
		.def("FileExtension", +[]() {
				return This::FileExtension();
			})
		.staticmethod("FileExtension")
		.def("__repr__",
			+[](const This&) {
				return pxr::TfStringPrintf(
						   "JsonManifestSerializer(schema='%s', version=%d)",
						   This::GetSchemaName().c_str(),
						   This::GetSchemaVersion());
			})
		;
}

#endif // USE_USD_SDK
