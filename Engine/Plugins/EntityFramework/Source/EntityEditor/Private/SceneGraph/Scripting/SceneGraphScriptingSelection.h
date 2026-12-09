// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Framework/TypedElementHandle.h"

class UObject;
class UTypedElementSelectionSet;
class UWorld;

/** The selection of the level editor and of an open asset editor. */
namespace UE::SceneGraphScripting
{
	/** An editor's selection set and the world that editor shows. */
	struct FEditorSelection
	{
		UTypedElementSelectionSet* SelectionSet = nullptr;
		const UWorld* World = nullptr;
	};

	/** The level editor's selection. Raises and returns a null selection set when no level editor is open. */
	FEditorSelection FindLevelEditorSelection();

	/**
	 * The selection of the editor Asset is open in.
	 * Raises and returns a null selection set when that editor is not open or does not show entities.
	 */
	FEditorSelection FindAssetEditorSelection(const UObject& Asset);

	/** The element an editor showing World selects for an entity or an entity component of that world. Unset for anything else. */
	FTypedElementHandle AcquireSelectionElement(const UObject* Object, const UWorld* World);
}
