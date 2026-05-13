// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/assetDefinitionRegistry.h"
#include "UsdPregen/extAssetDefinition.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/operators.hpp"
#include "pxr/base/tf/pyResultConversions.h"
#include "pxr/base/tf/pySingleton.h"
#include "pxr/usd/usd/pyConversions.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

PREGEN_NAMESPACE_OPEN_SCOPE

struct _DefinitionRegistryTestHelper
{
	static void reset() {
		AssetDefinitionRegistry::GetInstance()._entries.clear();
	}
};

PREGEN_NAMESPACE_CLOSE_SCOPE

void wrapAssetDefinitionRegistry()
{
	using This = AssetDefinitionRegistry;
	using ThisPtr = pxr::TfWeakPtr<AssetDefinitionRegistry>;

	using RefPolicy = return_value_policy<reference_existing_object>;

	class_<This, ThisPtr, noncopyable>("AssetDefinitionRegistry", no_init)
		.def(pxr::TfPySingleton())
		.def("AddDefinition", &This::AddDefinition,
			RefPolicy(), "Returns a valid ExtAssetDefinition or None")
		.def("GetDefinition", &This::GetDefinition,
			RefPolicy(), "Returns a valid ExtAssetDefinition or None")
		.def("GetAllDefinitions", &This::GetAllDefinitions,
			return_value_policy<pxr::TfPySequenceToList>())
	;

	def("_reset_definition_registry", &_DefinitionRegistryTestHelper::reset);
}

#endif // USE_USD_SDK
