// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/manifestSerializer.h"
#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapManifestSerializer()
{
	using This = ManifestSerializer;

	class_<This, noncopyable>
		("ManifestSerializer", no_init)
		.def("GetEncoding",
			+[](const This& s) -> std::string {
				return s.GetEncoding();
			})
		.def("GetFileExtension",
			+[](const This& s) -> std::string {
				return s.GetFileExtension();
			})
		.def("Serialize",
			+[](const This& s,
				const Manifest& manifest,
				ManifestPayload& payload)
			{
				return s.Serialize(manifest, payload);
			})
		.def("Deserialize",
			+[](const This& s,
				const ManifestPayload& payload)
			{
				return s.Deserialize(payload);
			})
		.def("__repr__",
			+[](const This&) {
				return "ManifestSerializer()";
			})
		;
}

#endif // USE_USD_SDK
