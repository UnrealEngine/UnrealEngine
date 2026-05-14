// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdIncludesStart.h"
#include "pxr/base/arch/export.h"
#include "pxr/external/boost/python.hpp"
#include "UsdIncludesEnd.h"

#define _WRAP(x) ARCH_HIDDEN void wrap ## x (); wrap ## x ()

PXR_BOOST_PYTHON_MODULE(UsdPregen)
{

	// ensure Sdf and Tf converters are registered
	using namespace pxr::pxr_boost::python;
	try {
		import("pxr.Sdf");
	 	import("pxr.Tf");
	} catch (...) {
		PyErr_Print();
	}

	_WRAP(StorageInterface);
	_WRAP(ManifestSerializer);

	_WRAP(AssetDefinitionRegistry);
	_WRAP(StoragePluginOptions);
	_WRAP(DefaultStoragePlugin);
	_WRAP(DiscoveryOptions);
	_WRAP(DiscoveryPlugin);
	_WRAP(ExtAssetDefinition);
	_WRAP(ManifestTypes);
	_WRAP(Manifest);
	_WRAP(JsonManifestSerializer);
	_WRAP(PermutationOps);
	_WRAP(PrimPermutation);
	_WRAP(Target);
	_WRAP(SceneTracker);
	_WRAP(TrackedPrim);
	_WRAP(SceneDiscovery);
}

#endif // USE_USD_SDK
