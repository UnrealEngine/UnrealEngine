// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/extAssetDefinition.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/operators.hpp"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapExtAssetDefinition()
{
	typedef ExtAssetDefinition This;

	class_<This>
		("ExtAssetDefinition", no_init)

		.def(init<>())

		.def(init<const std::string&,
				  const std::string&,
				  const pxr::SdfAssetPath&>(
			(arg("name"),
			 arg("version"),
			 arg("identifier"))))

		.def(init<const std::string&,
				  const std::string&,
				  const pxr::SdfAssetPath&,
				  const std::string&>(
			(arg("name"),
			 arg("version"),
			 arg("identifier"),
			 arg("customUniqueId"))))

		.def(init<const std::string&,
				  const std::string&,
				  const pxr::SdfAssetPath&,
				  const pxr::VtDictionary&>(
			(arg("name"),
			 arg("version"),
			 arg("identifier"),
			 arg("metadata"))))

		.def(init<const std::string&,
				  const std::string&,
				  const pxr::SdfAssetPath&,
				  const std::string&,
				  const pxr::VtDictionary&>(
			(arg("name"),
			 arg("version"),
			 arg("identifier"),
			 arg("customUniqueId"),
			 arg("metadata"))))

		.def("GetName", +[](const This& defn) -> std::string {
			return defn.GetName();
		})

		.def("GetVersion", +[](const This& defn) -> std::string {
			return defn.GetVersion();
		})

		.def("GetIdentifier", +[](const This& defn) -> pxr::SdfAssetPath {
			return defn.GetIdentifier();
		})

		.def("GetUniqueId", +[](const This& defn) -> std::string {
			return defn.GetUniqueId();
		})

		.def("GetMetadata", +[](const This& defn) -> object {
			const auto& metadata = defn.GetMetadata();
			return metadata ? object(*metadata) : object();
		})

		.def("HasCustomUniqueId", &This::HasCustomUniqueId)

		.def("HasMetadata", &This::HasMetadata)

		.def("IsValid", +[](const This& defn) -> bool {
			return defn.IsValid();
		})

		.def("HasSameFields", &This::HasSameFields)
		.staticmethod("HasSameFields")

		.def("__bool__", &This::operator bool)

		.def("__repr__", +[](const This& defn) -> std::string {
			std::string reason;
			if (defn.IsValid(&reason)) {
				return
					pxr::TfStringPrintf(
						"ExtAssetDefinition(name='%s', version='%s', identifier'%s', uniqueId='%s')"
						, defn.GetName().c_str()
						, defn.GetVersion().c_str()
						, defn.GetIdentifier().GetAuthoredPath().c_str()
						, defn.GetUniqueId().c_str()
					);
			}
			return pxr::TfStringPrintf("invalid definition - %s", reason.c_str());
		})

		.def("__hash__", +[](const This & defn) -> std::size_t {
			return std::hash<std::string>{}(defn.GetUniqueId());
		})

		.def(self == self)
		.def(self != self)
	;
}

#endif // USE_USD_SDK
