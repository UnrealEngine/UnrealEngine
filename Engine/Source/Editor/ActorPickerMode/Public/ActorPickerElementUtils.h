// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API ACTORPICKERMODE_API

class FText;
class UObject;
struct FTypedElementHandle;

namespace UE::ActorPicker
{
	/**
	 * @return The UObject a picked viewport element stands for, or nullptr when it has none.
	 * Instanced static mesh instance elements return nullptr before selection remapping, so a hit on a selectable instance
	 * never picks the owning actor. With per-instance selection disabled the hit arrives as the component element instead,
	 * and picks the owner as a viewport click would select it.
	 * Other elements are mapped to what a viewport click would select, against the current level editor selection; an element
	 * the selection set maps to nothing, such as an entity with no readable ancestor in the editing scope, returns nullptr.
	 * With TEDS enabled, a scene graph entity resolves to its outermost unselected, selectable prefab ancestor, stopping
	 * before an implicitly selected or unselectable ancestor; under enforced access specifiers the target can then move up
	 * to the nearest readable ancestor, or resolve to nothing. Without TEDS, it stays the hit entity. Picking does not
	 * update editor selection, so repeated picks with unchanged selection resolve to the same target.
	 * An entity proxy actor's components forward to that entity, and a child actor to its parent. A component resolves to its
	 * owning actor, and an actor to its root selection parent when it has one; otherwise an element resolves to the object
	 * the Details panel edits for it, which maps a legacy entity proxy actor to its entity. Elements with no resolved UObject
	 * return nullptr.
	 * Whether the result could be selected is not checked, so an element in a locked level is still picked, as an actor
	 * in one always has been.
	 */
	UE_API UObject* GetPickedObject(const FTypedElementHandle& InElementHandle);

	/** @return The display name of an object GetPickedObject resolved, as the Details panel shows it, or a generic label for nullptr. */
	UE_API FText GetPickedObjectDisplayName(UObject* InPickedObject);
}

#undef UE_API
