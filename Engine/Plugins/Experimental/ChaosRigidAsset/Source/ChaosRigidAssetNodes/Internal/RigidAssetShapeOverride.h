// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/ShapeElem.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "RigidAssetShapeOverride.generated.h"

struct FManagedArrayCollection;
struct FPhysicsAssetDataflowState;

/**
 * An authored replacement for a single collision element that a geometry generator produced upstream.
 *
 * Overrides are absolute: the stored element replaces the generated one outright, so an edited shape
 * stops tracking its generator. Elements with no override still regenerate normally, which is what
 * makes it worth editing inside the graph rather than on the baked asset.
 */
USTRUCT()
struct FRigidAssetShapeOverride
{
	GENERATED_BODY()

	/** Body the overridden element belongs to. */
	UPROPERTY(EditAnywhere, Category = Shape)
	FName BoneName;

	UPROPERTY(EditAnywhere, Category = Shape)
	TEnumAsByte<EAggCollisionShape::Type> ShapeType = EAggCollisionShape::Unknown;

	/** Which of the body's elements of this type, in the order the generator produced them. */
	UPROPERTY(EditAnywhere, Category = Shape, meta = (ClampMin = 0))
	int32 ShapeIndex = 0;

	/**
	 * The replacement element. Held in an aggregate so that one member covers every element type;
	 * exactly one element is stored, and it is of ShapeType.
	 */
	UPROPERTY(EditAnywhere, Category = Shape)
	FKAggregateGeom Shape;

	/** Whether both overrides address the same generated element, disregarding the stored geometry. */
	bool AddressesSameShapeAs(const FRigidAssetShapeOverride& Other) const
	{
		return BoneName == Other.BoneName && ShapeType == Other.ShapeType && ShapeIndex == Other.ShapeIndex;
	}
};

namespace UE::Chaos::RigidAsset
{
	/** Reported for an override whose generated element no longer exists, so the caller can surface it. */
	using FShapeOverrideWarning = TFunctionRef<void(const FString&)>;

	/**
	 * Replace the addressed elements of State's bodies with the overridden ones.
	 * Overrides that no longer resolve to an element are skipped and reported through OnWarning.
	 */
	void ApplyShapeOverrides(
		FPhysicsAssetDataflowState& State,
		TConstArrayView<FRigidAssetShapeOverride> Overrides,
		FShapeOverrideWarning OnWarning);

	/** Copy the single element held by Source into Target, replacing whatever Target held. */
	CHAOSRIGIDASSETNODES_API bool CopySingleElement(const FKAggregateGeom& Source, EAggCollisionShape::Type ShapeType, FKShapeElem& Target);

	/** Add a copy of Element to whichever of Target's per-type arrays it belongs in. */
	CHAOSRIGIDASSETNODES_API void AppendElement(FKAggregateGeom& Target, const FKShapeElem& Element);

	/** Wrap one element in an aggregate on its own, as FRigidAssetShapeOverride::Shape stores it. */
	CHAOSRIGIDASSETNODES_API void MakeSingleElementAggregate(const FKShapeElem& Element, FKAggregateGeom& OutAggregate);

	/**
	 * Write a transform back into an element.
	 * FKShapeElem exposes GetTransform virtually but leaves the setter to each concrete type, so
	 * moving an element through a base pointer needs this.
	 */
	CHAOSRIGIDASSETNODES_API bool SetElementTransform(FKShapeElem& Element, const FTransform& Transform);

	/**
	 * The element types the shape editing tool can address, in the order it assigns indices to them.
	 * Tapered capsules are absent because the tool cannot manipulate them.
	 */
	CHAOSRIGIDASSETNODES_API TConstArrayView<EAggCollisionShape::Type> GetEditableShapeTypes();

	/**
	 * Whether two elements have the same type, placement and dimensions.
	 * Compared loosely, because the values have been through a gizmo and back.
	 */
	CHAOSRIGIDASSETNODES_API bool AreElementsEquivalent(const FKShapeElem& A, const FKShapeElem& B);

	/**
	 * Write the overrides into a tool-node snapshot's collection, replacing anything already there.
	 *
	 * A managed array collection only holds a fixed set of column types, and FKAggregateGeom is not
	 * one of them, so each override's geometry travels as exported struct text. That also keeps the
	 * payload readable and tolerant of the element types gaining fields later.
	 */
	void SaveShapeOverridesToCollection(TConstArrayView<FRigidAssetShapeOverride> Overrides, FManagedArrayCollection& OutCollection);

	/** Read back what SaveShapeOverridesToCollection wrote. Yields nothing for a collection without the group. */
	void LoadShapeOverridesFromCollection(const FManagedArrayCollection& Collection, TArray<FRigidAssetShapeOverride>& OutOverrides);

	/** A tally of the overrides by shape type, for the snapshot list - "1 box, 2 spheres". */
	FString DescribeShapeOverrides(TConstArrayView<FRigidAssetShapeOverride> Overrides);
}
