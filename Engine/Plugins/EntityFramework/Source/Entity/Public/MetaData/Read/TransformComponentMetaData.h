// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "TransformComponentMetaData.generated.h"

#if WITH_EDITORONLY_DATA

struct FEntityMetaDataComposedRecord;

/**
 * The values of an entity's transform component, read from the entity's metadata (BuildTransformComponentValues,
 * UE::EntityMetaData::Read::ReadComponentValues) instead of the live component.
 *
 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M, which map M moves to 1600 on X relative to Truck_1's parent, with
 * no origin set: LocalTransform holds that translation (map M's override), bOriginSet is false (no level sets an origin).
 */
USTRUCT()
struct FEntityMetaDataTransformComponentValues
{
	GENERATED_BODY()

	/**
	 * The local transform: relative to the parent, or to the origin when one is set (verse::transform_component::GetOriginVerseName). The
	 * world transform composes the local transforms down the ancestor chain (UE::EntityMetaData::Read::BuildWorldTransform).
	 */
	UPROPERTY()
	FTransform LocalTransform;

	/**
	 * Whether an origin is set, at some level or by the component's class defaults: the record does not hold the origin, so the world
	 * transform cannot be composed across it (FEntityMetaDataComposedComponent::IsUnrecordedValueSet).
	 *
	 * Example: a prefab P_Truck whose root entity's transform component sets an origin: true for P_Truck's root entity and every inheritance
	 * level composed over it, such as an instance of P_Truck in a map (the origin is set at P_Truck's level).
	 */
	UPROPERTY()
	bool bOriginSet = false;
};

namespace UE::EntityMetaData::Read
{

/**
 * Builds the values of the record's transform component (FEntityMetaDataTransformComponentValues).
 *
 * Results:
 *   - complete: the composed payload holds the whole local transform, every inheritance level applied over the class defaults;
 *   - false, Out untouched, when the record has no transform component, or the component's payload has no local transform.
 *
 * Edge cases:
 *   - an origin property the class no longer has reads as set (bOriginSet): nothing then says whether an origin is set, and the record
 *     validation reports the missing property (the TransformComponentRecordRules validation, GetTransformComponentRecordValidationName).
 */
ENTITY_API bool BuildTransformComponentValues(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataTransformComponentValues& Out);

/**
 * Whether a recorded field of a transform component is the local transform, the one BuildTransformComponentValues reads. InField is a
 * payload field name (the name of the property it comes from), compared by the property's Verse name.
 *
 * Example: the first segment of a stale field path of the transform component: true when it names the local transform (whose read is then
 * stale).
 */
ENTITY_API bool IsLocalTransformField(FName InField);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA
