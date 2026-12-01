// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Misc/VersePath.h"

class UClass;
class UObject;

namespace verse
{
class entity;
}

// Everything here is game-thread only.
namespace UE::SceneGraph::Style
{

using FCascadeObjects = TArray<const UObject*, TInlineAllocator<8>>;

/**
 * The entity followed by its components, in cascade order. The components are the ones entity::GetComponents() returns
 * to the Verse code at CallerPath: pending additions and removals count, and Entity.EnforceAccessSpecifiers hides the
 * components that code cannot access.
 */
COMPONENT_API void CollectCascadeObjects(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath,
	FCascadeObjects& Out);

/**
 * The first object of StyleType at Objects[FirstIndex..] of Entity, then up the parent chain as far as the style scopes
 * let StyleType through. StyleType is an interface the object's class implements or a class it derives from.
 * Verse passes only castable style types, which are never parametric, so the UClass identifies the type exactly.
 * Components, style scopes included, are seen as CollectCascadeObjects sees them for CallerPath.
 */
const UObject* FindImplementer(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath,
	TConstArrayView<const UObject*> Objects, int32 FirstIndex, const UClass* StyleType);

/**
 * The style cascaded down to Self for the Verse code at CallerPath: the first StyleType after Self in its owner's cascade
 * objects, then up the parent chain. When Self is not among its owner's cascade objects, as a removed component that
 * still names its entity, the owner's objects are skipped and the cascade continues at the parent.
 */
COMPONENT_API const UObject* FindCascadedStyle(const UObject* Self, const UE::Core::FWeakVersePath& CallerPath,
	const UClass* StyleType);

/** Module lifetime of the style caches; the Component module calls them. */
void StartupStyles();
void ShutdownStyles();

#if WITH_DEV_AUTOMATION_TESTS
/** Tests attach plain style objects to an entity; they cascade after its components and count as owned by it. */
COMPONENT_API void SetTestStyleObjects(const verse::entity& Entity, TConstArrayView<UObject*> Objects);
COMPONENT_API void ClearTestStyleObjects();
#endif

} // namespace UE::SceneGraph::Style
