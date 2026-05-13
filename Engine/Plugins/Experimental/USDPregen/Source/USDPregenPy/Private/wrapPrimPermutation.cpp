// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/primPermutation.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/base/tf/pyResultConversions.h"
#include "pxr/base/tf/stringUtils.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

void wrapPrimPermutation()
{
	using This = PrimPermutation;

	class_<This>
		("PrimPermutation", init<const pxr::SdfPath&>())
		.def("GetPath",
			 +[](const This& perm) -> pxr::SdfPath {
				return perm.GetPath();
			 })
		.def("GetUniqueId", &This::GetUniqueId)
		.def("AppendOp", &This::AppendOp)
		.def("GetOps",
			 +[](const This& perm) -> PermutationOpVector {
				 return perm.GetOps();
			 },
			 return_value_policy<pxr::TfPySequenceToList>())
		.def("GetConsumesDescendants", &This::GetConsumesDescendants)
		.def("SetConsumesDescendants", &This::SetConsumesDescendants)
		.def("IsEmpty", &This::IsEmpty)
		.def("__repr__",
			 +[](const This& perm) -> std::string {
				 return
					 pxr::TfStringPrintf(
						 "PrimPermutation(uid='%s')"
						 , perm.GetUniqueId().c_str()
					 );
			 })
	;
}

#endif // USE_USD_SDK
