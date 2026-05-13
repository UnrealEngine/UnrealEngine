// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/sceneTracker.h"

#include "UsdPregen/discoveryOptions.h"
#include "UsdPregen/target.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/pyFunction.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/make_constructor.hpp"
#include "UsdIncludesEnd.h"

#include <memory>
#include <string>

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

namespace
{

std::shared_ptr<TrackedPrim>
_TrackedPrim_enter(std::shared_ptr<TrackedPrim> trackedPrim)
{
	return trackedPrim;
}

bool
_TrackedPrim_exit(std::shared_ptr<TrackedPrim> trackedPrim,
	object exc_type, object exc, object tb)
{
	// Returning false means do not suppress exceptions
	return false;
}

} // anonymous namespace

void wrapTrackedPrim()
{
	typedef TrackedPrim This;

	class_<This, std::shared_ptr<TrackedPrim>, noncopyable>
		("TrackedPrim", no_init)
		.def("HasUnprocessedPermutations", &This::HasUnprocessedPermutations)
		.def("PrepareNextPermutation", &This::PrepareNextPermutation)

		// context manager support
		.def("__enter__", &_TrackedPrim_enter)
		.def("__exit__",  &_TrackedPrim_exit)
	;
}

namespace
{

object
_StartTrackingPrim(SceneTracker& tracker, const pxr::UsdPrim& prim)
{
	object py_self{
		std::make_shared<TrackedPrim>(tracker.StartTrackingPrim(prim))
	};
	return py_self;
}

} // anonymous namespace

void wrapSceneTracker()
{
	typedef SceneTracker This;

	pxr::TfPyFunctionFromPython<void(const pxr::SdfPath&, const TargetUid&)>();

	scope s = class_<This, SceneTrackerRefPtr, noncopyable>
		("SceneTracker", no_init)
		.def("__init__", make_constructor(
			+[](const pxr::UsdStageRefPtr& stage) {
				SceneTrackerRefPtr tracker = SceneTracker::Create(stage);
				if (!tracker)
				{
					PyErr_SetString(PyExc_RuntimeError, "Failed to create SceneTracker");
					throw_error_already_set();
				}
				return tracker;
			},
			default_call_policies(),
			(arg("stage"))))
		.def("__init__", make_constructor(
			+[](const pxr::UsdStageRefPtr& stage, const DiscoveryOptions& options) {
				SceneTrackerRefPtr tracker = SceneTracker::Create(stage, options);
				if (!tracker)
				{
					PyErr_SetString(PyExc_RuntimeError, "Failed to create SceneTracker");
					throw_error_already_set();
				}
				return tracker;
			},
			default_call_policies(),
			(arg("stage"),
			 arg("options"))))
		.def("GetTargetData", &This::GetTargetData)
		.def("HasErrors", &This::HasErrors)
		.def("SaveDataLayer", &This::SaveDataLayer)
		.def("SetTargetCreatedCallback", &This::SetTargetCreatedCallback)
		.def("RemoveTargetCreatedCallback", &This::RemoveTargetCreatedCallback)
		.def("StartTrackingPrim", &_StartTrackingPrim)
	;
}

#endif // USE_USD_SDK
