// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storageOptions.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "UsdIncludesEnd.h"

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
		"storagePluginName",
		"manifestDir",
		"packageSubPathTemplate"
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

void wrapStorageOptions()
{
	typedef StorageOptions This;

	class_<This>("StorageOptions")
		.def(init<>())

		.def_readwrite("storagePluginName",
			&This::storagePluginName)

		.def_readwrite("manifestDir",
			&This::manifestDir)

		.def_readwrite("packageSubPathTemplate",
			&This::packageSubPathTemplate)

		.def("__setattr__", &_Options_setattr)
		.def(self == self)
		.def(self != self)
	;
}

#endif // USE_USD_SDK
