// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Transform.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData::Read
{

/**
 * The world transform of a node: the node's local transform composed over its parent node's world transform.
 *
 * Results (the rules are BuildWorldTransform's, which reads this provider):
 *   - the status: the worst of the entity's and its ancestors' local transforms;
 *   - Unavailable, with UnrecordedValueSet, when a local transform on the way is relative to an origin;
 *   - NotPresent lists the entity's own issues only; every other status lists its ancestors' too;
 *   - the whole read result is cached, stale and unavailable fields included.
 */
struct FWorldTransformProvider
{
	using FValue = FTransform;
	static constexpr EResolvedEntityInvalidation Invalidation = EResolvedEntityInvalidation::NodeAndSubtree;
	static UE_API FName GetName();
	static UE_API FString ToString(const FTransform& InValue);
	static UE_API void Compute(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode, TResolvedEntityValue<FTransform>& Out);
};

} // namespace UE::EntityMetaData::Read

#undef UE_API
