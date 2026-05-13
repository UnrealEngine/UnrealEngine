// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/sceneDiscovery.h"

#include "UsdPregen/discoveryOptions.h"
#include "UsdPregen/target.h"
#include "UsdPregen/sceneTracker.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/extract.hpp"
#include "UsdIncludesEnd.h"

using namespace pxr::pxr_boost::python;

PREGEN_NAMESPACE_USING_DIRECTIVE

namespace
{

object _TraverseAndFindTargets(SceneDiscovery& traversal)
{
	SceneDiscovery::ResultMap results;
	bool success = traversal.TraverseAndFindTargets(results);
	dict py_results;
	for (auto const& [path, vec] : results)
	{
		list py_list;
		for (const TargetUid& uid : vec)
		{
			py_list.append(uid);
		}
		py_results[path] = tuple(py_list);
	}

	return make_tuple(success, py_results);
}

} // anonymous namespace

void wrapSceneDiscovery()
{
	typedef SceneDiscovery This;

	class_<This, noncopyable>
		("SceneDiscovery", no_init)
		.def(init<pxr::UsdStageRefPtr>((arg("stage"))))
		.def(init<pxr::UsdStageRefPtr, DiscoveryOptions>((arg("stage"), arg("options"))))
		.def("GetTargetData", &This::GetTargetData)
		.def("TraverseAndFindTargets", &_TraverseAndFindTargets)
		.def("SaveDiscoveryData", &This::SaveDiscoveryData)
	;
}

#endif // USE_USD_SDK
