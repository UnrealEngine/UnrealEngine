// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/discoveryOptions.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/pyEnum.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "UsdIncludesEnd.h"

#include <memory>
#include <set>
#include <string>

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

namespace {

void
_Options_setattr(object obj, str name, object value)
{
	// Helper to prevent invalid field names from going
	// undetected when set via python.
	static const std::set<std::string> fieldNames
	{
		"discoveryMode",
		"discoveryPluginName",
		"definitionPrefix",
		"initialPath",
		"purposes",
		"excludeVariantSets",
		"assetIdentifierFallback",
		"assetVersionFallback",
		"traversalPredicate"
	};

	const std::string nameStr = extract<std::string>(name);

	if (fieldNames.count(nameStr))
	{
		// Delegate to default behavior
		object object_type(handle<>(borrowed((PyObject*)&PyBaseObject_Type)));
		object base_setattr = object_type.attr("__setattr__");
		base_setattr(obj, name, value);
	}
	else
	{
		PyErr_SetString(PyExc_AttributeError,
			("Unknown attribute: " + nameStr).c_str());
		throw_error_already_set();
	}
}

} // anonymous namespace

void wrapDiscoveryOptions()
{
	pxr::TfPyWrapEnum<DiscoveryMode>();
	pxr::TfPyWrapEnum<IdentifierFallbackMode>();
	pxr::TfPyWrapEnum<VersionFallbackMode>();

	typedef DiscoveryOptions This;

	class_<This>("DiscoveryOptions")
		.def(init<>())

		.def_readwrite("discoveryMode",
			&This::discoveryMode)

		.def_readwrite("discoveryPluginName",
			&This::discoveryPluginName)

		.def_readwrite("definitionPrefix",
			&This::definitionPrefix)

		.def_readwrite("purposes",
			&This::purposes)

		.def_readwrite("excludeVariantSets",
			&This::excludeVariantSets)

		.def_readwrite("initialPath",
			&This::initialPath)

		.def_readwrite("assetIdentifierFallback",
			&This::assetIdentifierFallback)

		.def_readwrite("assetVersionFallback",
			&This::assetVersionFallback)

		.def_readwrite("traversalPredicate",
			&This::traversalPredicate)

		.def("__setattr__", &_Options_setattr)
		.def(self == self)
		.def(self != self)
	;
}

#endif // USE_USD_SDK
