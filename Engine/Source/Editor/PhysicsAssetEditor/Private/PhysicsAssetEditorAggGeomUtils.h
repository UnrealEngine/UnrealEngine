// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/ShapeElem.h"

#include <type_traits>

namespace UE::PhysicsAssetEditor
{

/**
 * Calls OperatorFn(Type, Collection) with the element array in AggGeom that holds primitives of shape type Type.
 * AggGeom may be const or non-const - the collection passed to OperatorFn has matching constness.
 * Only the collection for Type is instantiated, so OperatorFn need only support that collection's element type.
 */
template<EAggCollisionShape::Type Type, typename AggGeomType, typename OperatorType>
void ForAggGeomTypeCollection(AggGeomType& AggGeom, OperatorType&& OperatorFn)
{
	static_assert(std::is_same_v<std::remove_const_t<AggGeomType>, FKAggregateGeom>, "AggGeom must be an FKAggregateGeom");

	if constexpr (Type == EAggCollisionShape::Sphere)					{ OperatorFn(Type, AggGeom.SphereElems); }
	else if constexpr (Type == EAggCollisionShape::Box)					{ OperatorFn(Type, AggGeom.BoxElems); }
	else if constexpr (Type == EAggCollisionShape::Sphyl)				{ OperatorFn(Type, AggGeom.SphylElems); }
	else if constexpr (Type == EAggCollisionShape::Convex)				{ OperatorFn(Type, AggGeom.ConvexElems); }
	else if constexpr (Type == EAggCollisionShape::TaperedCapsule)		{ OperatorFn(Type, AggGeom.TaperedCapsuleElems); }
	else if constexpr (Type == EAggCollisionShape::LevelSet)			{ OperatorFn(Type, AggGeom.LevelSetElems); }
	else if constexpr (Type == EAggCollisionShape::SkinnedLevelSet)		{ OperatorFn(Type, AggGeom.SkinnedLevelSetElems); }
	else if constexpr (Type == EAggCollisionShape::MLLevelSet)			{ OperatorFn(Type, AggGeom.MLLevelSetElems); }
	else if constexpr (Type == EAggCollisionShape::SkinnedTriangleMesh)	{ OperatorFn(Type, AggGeom.SkinnedTriangleMeshElems); }
	else
	{
		static_assert(sizeof(AggGeomType) == 0, "Shape type has no corresponding FKAggregateGeom collection");
	}
}

/**
 * Calls OperatorFn(Type, Collection) for the collection of each of the listed shape types, in the order they are listed.
 * e.g. ForEachAggGeomCollectionOfType<EAggCollisionShape::Sphere, EAggCollisionShape::Box>(AggGeom, OperatorFn);
 */
template<EAggCollisionShape::Type... Types, typename AggGeomType, typename OperatorType>
void ForEachAggGeomCollectionOfType(AggGeomType& AggGeom, OperatorType&& OperatorFn)
{
	(ForAggGeomTypeCollection<Types>(AggGeom, OperatorFn), ...);
}

/** Calls OperatorFn(Type, Collection) for every primitive collection in AggGeom. */
template<typename AggGeomType, typename OperatorType>
void ForEachAggGeomCollection(AggGeomType& AggGeom, OperatorType&& OperatorFn)
{
	ForEachAggGeomCollectionOfType<
		EAggCollisionShape::Sphere,
		EAggCollisionShape::Box,
		EAggCollisionShape::Sphyl,
		EAggCollisionShape::Convex,
		EAggCollisionShape::TaperedCapsule,
		EAggCollisionShape::LevelSet,
		EAggCollisionShape::SkinnedLevelSet,
		EAggCollisionShape::MLLevelSet,
		EAggCollisionShape::SkinnedTriangleMesh>(AggGeom, OperatorFn);
}

/**
 * Calls OperatorFn(Type, Collection) with the collection in AggGeom that holds primitives of the supplied runtime shape type.
 * Does nothing for shape types that have no corresponding collection.
 * OperatorFn is instantiated for every collection type, so it must support all element types.
 */
template<typename AggGeomType, typename OperatorType>
void ForAggGeomTypeCollection(const EAggCollisionShape::Type Type, AggGeomType& AggGeom, OperatorType&& OperatorFn)
{
	switch (Type)
	{
	case EAggCollisionShape::Sphere:				ForAggGeomTypeCollection<EAggCollisionShape::Sphere>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::Box:					ForAggGeomTypeCollection<EAggCollisionShape::Box>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::Sphyl:					ForAggGeomTypeCollection<EAggCollisionShape::Sphyl>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::Convex:				ForAggGeomTypeCollection<EAggCollisionShape::Convex>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::TaperedCapsule:		ForAggGeomTypeCollection<EAggCollisionShape::TaperedCapsule>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::LevelSet:				ForAggGeomTypeCollection<EAggCollisionShape::LevelSet>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::SkinnedLevelSet:		ForAggGeomTypeCollection<EAggCollisionShape::SkinnedLevelSet>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::MLLevelSet:			ForAggGeomTypeCollection<EAggCollisionShape::MLLevelSet>(AggGeom, OperatorFn); break;
	case EAggCollisionShape::SkinnedTriangleMesh:	ForAggGeomTypeCollection<EAggCollisionShape::SkinnedTriangleMesh>(AggGeom, OperatorFn); break;
	default:
		break;
	}
}

/** Calls Operation(Element) for every primitive in AggregateGeometry that could be included in an RBAN simulation. */
template<typename OperationType>
void ForEachRBANPrimitive(FKAggregateGeom& AggregateGeometry, OperationType& Operation)
{
	// TODO: Add support for FKTaperedCapsuleElem
	ForEachAggGeomCollectionOfType<EAggCollisionShape::Sphere, EAggCollisionShape::Box, EAggCollisionShape::Sphyl>(AggregateGeometry,
		[&Operation](const EAggCollisionShape::Type, auto& Collection)
		{
			for (auto& Element : Collection)
			{
				Operation(Element);
			}
		});
}

/** Returns the lower case name used for shape type Type in auto-generated primitive names, e.g. "sphere". */
inline const TCHAR* ConvertAggCollisionShapeTypeToDisplayName(const EAggCollisionShape::Type Type)
{
	switch (Type)
	{
	case EAggCollisionShape::Sphere:					return TEXT("sphere");
	case EAggCollisionShape::Box:						return TEXT("box");
	case EAggCollisionShape::Sphyl:						return TEXT("capsule");
	case EAggCollisionShape::Convex:					return TEXT("convex");
	case EAggCollisionShape::TaperedCapsule:			return TEXT("tapered_capsule");
	case EAggCollisionShape::LevelSet:					return TEXT("level_set");
	case EAggCollisionShape::SkinnedLevelSet:			return TEXT("skinned_level_set");
	case EAggCollisionShape::MLLevelSet:				return TEXT("ml_level_set");
	case EAggCollisionShape::SkinnedTriangleMesh:		return TEXT("skinned_triangle_mesh");
	default:											return TEXT("");
	}
}

} // namespace UE::PhysicsAssetEditor
