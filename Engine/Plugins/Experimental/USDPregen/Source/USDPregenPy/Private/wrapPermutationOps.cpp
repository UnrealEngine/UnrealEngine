// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/permutationOps.h"

#include "UsdIncludesStart.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/base/tf/pyResultConversions.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

namespace
{

void _wrapPermutationOp()
{
	using This = PermutationOp;

	class_<This, PermutationOpRefPtr, noncopyable>
		("PermutationOp", no_init)
		.def("GetUniqueId", &This::GetUniqueId)
		.def("Apply", &This::Apply)
	;
}

void _wrapUsdVariantPermutationOp()
{
	using This = UsdVariantPermutationOp;

	class_<This, UsdVariantPermutationOpRefPtr, bases<PermutationOp>, noncopyable>
		("UsdVariantPermutationOp", no_init)
		.def(init<const std::string&, const std::string&>(
			(arg("variantSet"),
			 arg("variant"))))
		.def("GetVariantSelection", &This::GetVariantSelection)
		.def("FromSerialized", &This::FromSerialized,
			(arg("variantSet"), arg("variant")))
		.staticmethod("FromSerialized")
	;
}

void _wrapUsdInheritPermutationOp()
{
	using This = UsdInheritPermutationOp;

	class_<This, UsdInheritPermutationOpRefPtr, bases<PermutationOp>, noncopyable>
		("UsdInheritPermutationOp", no_init)
		.def(init<const pxr::SdfPath&, pxr::SdfListOpType>(
			(arg("pathToInherit"),
			 arg("listOpType") = pxr::SdfListOpTypePrepended)))
		.def("GetPathToInherit", &This::GetPathToInherit,
			return_value_policy<return_by_value>())
		.def("GetListOpType", &This::GetListOpType)
		.def("FromSerialized", &This::FromSerialized,
			(arg("pathToInherit"),
			 arg("listOpType") = pxr::SdfListOpTypePrepended))
		.staticmethod("FromSerialized")
		;
}

void _wrapSchemaApplyPermutationOp()
{
	using This = SchemaApplyPermutationOp;

	class_<This, SchemaApplyPermutationOpRefPtr, bases<PermutationOp>, noncopyable>
		("SchemaApplyPermutationOp", no_init)
		.def(init<const std::string&>((arg("schemaName"))))
		.def("GetSchemaName", &This::GetSchemaName)
		.def("FromSerialized", &This::FromSerialized, (arg("schemaName")))
		.staticmethod("FromSerialized")
	;
}

} // anonymous namespace

void wrapPermutationOps()
{
	_wrapPermutationOp();
	_wrapUsdVariantPermutationOp();
	_wrapUsdInheritPermutationOp();
	_wrapSchemaApplyPermutationOp();
}

#endif // USE_USD_SDK
