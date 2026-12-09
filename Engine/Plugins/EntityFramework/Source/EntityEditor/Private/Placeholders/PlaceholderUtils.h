// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"

class UObject;

namespace verse
{
	class entity;
}

namespace PlaceholderUtils
{
	/**
	 * Returns whether any of the object's properties reference a placeholder, either directly or through the
	 * object's own nested subobjects
	 */
	bool HasPlaceholderReferences(TNotNull<UObject*> Object);

	/**
	 * Returns the entity that owns the placeholder: an entity or component placeholder's parent entity, otherwise
	 * the nearest entity up the outer chain from a subobject placeholder. nullptr when no entity owns the placeholder.
	 */
	verse::entity* GetOwningEntityForPlaceholder(TNotNull<const UObject*> PlaceholderObject);
}
