// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementHandle.h"

class UObject;
class UTypedElementSelectionSet;

/** The level editor's selection. */
namespace UE::SceneGraphScripting
{
	/** The level editor's selection set. Raises and returns null when no level editor is open. */
	UTypedElementSelectionSet* GetLevelEditorSelectionSet();

	/** The element the level editor selects for an entity or an entity component of the level editor's world. Unset for anything else. */
	FTypedElementHandle AcquireSelectionElement(const UObject* Object);
}
