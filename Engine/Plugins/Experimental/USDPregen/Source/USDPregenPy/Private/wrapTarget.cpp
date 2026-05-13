// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/target.h"
#include "UsdPregen/extAssetDefinition.h"
#include "UsdPregen/permutationOps.h"

#include "UsdIncludesStart.h"
#include "pxr/base/tf/pyResultConversions.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/operators.hpp"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

namespace
{

void _wrapTargetUid()
{
	typedef TargetUid This;

	class_<This>
		("TargetUid")
		.def(init<>())
		.def(init<const std::string&>(
			(arg("definitionUid"))))
		.def(init<const std::string&, const std::string&>(
			(arg("definitionUid"),
			 arg("permutationUid"))))
		.def("GetDefinitionUid", &This::GetDefinitionUid)
		.def("GetPermutationUid", &This::GetPermutationUid)
		.def("HasPermutationUid", &This::HasPermutationUid)
		.def("IsValid", &This::IsValid)
		.def("__bool__", &This::operator bool)
		.def("__repr__", +[](const This& targetUid) -> std::string {
			return
				pxr::TfStringPrintf(
					"UsdPregen.TargetUid('%s')"
					, pxr::TfStringify(targetUid).c_str());
		})
		.def("__str__", +[](const This& targetUid) -> std::string {
			return pxr::TfStringify(targetUid);
		})
		.def("__hash__", +[](const This & targetUid) -> std::size_t {
			return std::hash<std::string>{}(pxr::TfStringify(targetUid));
		})
		.def(self == self)
		.def(self != self)
		.def(self < self)
	;
}

void _wrapTargetDefinitionEntry()
{
	typedef TargetDefinitionEntry This;

	class_<This>
		("TargetDefinitionEntry", no_init)
		.def("GetDefinition", &This::GetDefinition,
			return_internal_reference<>())
		.def("GetScenePath", +[](const This& target) -> pxr::SdfPath {
			return target.GetScenePath();
		})
		.def("GetPermutationOps", +[](const This& target) {
			    list result;
				for (const PermutationOpRefPtr& op : target.GetPermutationOps())
				{
					result.append(op);
				}
				return result;
		    })
	;
}

void _wrapTargetData()
{
	typedef TargetData This;

	class_<This, TargetDataRefPtr>
		("TargetData")
		.def(init<>())
		.def("GetUniqueId", &This::GetUniqueId)
		.def("NumDefinitionEntries", &This::NumDefinitionEntries)
		.def("GetDefinitionEntry", &This::GetDefinitionEntry,
			return_internal_reference<>())
		.def("GetDefinitionEntries", +[](const This& targetData) {
			    list result;
				for (const TargetDefinitionEntry& entry : targetData.GetDefinitionEntries())
				{
					result.append(entry);
				}
				return result;
		    })
		.def("GetDependencies", +[](const This& targetData) {
			    list result;
				for (const TargetUid& uid : targetData.GetDependencies())
				{
					result.append(uid);
				}
				return result;
		    })
		.def("GetEncapsulatedDefinitionPaths", +[](const This& targetData) {
			    object pySet(handle<>(PySet_New(nullptr)));
				for (const pxr::SdfPath& path : targetData.GetEncapsulatedDefinitionPaths())
				{
					PySet_Add(pySet.ptr(), object(path).ptr());
				}
				return pySet;
		    })
		.def("GetUnencapsulatedDefinitionPaths", +[](const This& targetData) {
			object pySet(handle<>(PySet_New(nullptr)));
			for (const pxr::SdfPath& path : targetData.GetUnencapsulatedDefinitionPaths())
			{
				PySet_Add(pySet.ptr(), object(path).ptr());
			}
			return pySet;
		})
		.def("GetPermutationOverlay", &This::GetPermutationOverlay)
		.def("IsValid", &This::IsValid)
		.def("__bool__", &This::operator bool)
		.def("__repr__", +[](const This& data) -> std::string {
			if (data.IsValid()) {
				return pxr::TfStringPrintf("UsdPregen.TargetData()");
			}
			return "invalid target";
		})
	 ;
}

} // anonymous namespace

void wrapTarget()
{
	_wrapTargetUid();
	_wrapTargetDefinitionEntry();
	_wrapTargetData();
}

#endif // USE_USD_SDK

