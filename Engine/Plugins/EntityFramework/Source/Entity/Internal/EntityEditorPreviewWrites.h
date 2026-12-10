// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/NotNull.h"

#if WITH_EDITOR

#include "Templates/UnrealTemplate.h"
#include "VersePropertyStateTracking.h"

class UObject;
class UWorld;

namespace UE::SceneGraphUtil
{
	/**
	 * Lets an editor preview (a tool that plays content on the entities of an editor world and puts them back afterwards) write
	 * to those entities the way runtime code would.
	 *
	 * While a scope is alive on the game thread, writes to entities of its world skip the authoring paths: IsAuthoringEntityData
	 * is false for them, so transform, component, tag and hierarchy writes make no edit-change notification, dirty package or
	 * external package, and automatic Verse property events are suspended, so a write records no override on the instance.
	 * entity::Modify never marks the package dirty for them. Runtime writes still call Modify(false), which records into an open
	 * transaction: a caller that may run inside one detaches GUndo itself.
	 *
	 * Writes made outside every scope are unchanged, and so are the authoring paths of other worlds' entities. The Verse property
	 * event suspension is not per world: while any scope is open, a Verse field write to any object on the game thread records no
	 * override.
	 * Open the scope only around the preview's own writes and restores, never across a frame: an edit a person makes
	 * while it is open would not dirty the level either. Scopes nest, also for the same world.
	 */
	class FScopedEditorPreviewWrites : public FNoncopyable
	{
	public:
		ENTITY_API explicit FScopedEditorPreviewWrites(TNotNull<const UWorld*> InWorld);
		ENTITY_API ~FScopedEditorPreviewWrites();

	private:
		const UWorld* World;
		verse::FScopeSuspendAutomaticPropertyEvents SuspendPropertyEvents;
	};

	/**
	 * Whether Object's world is inside an FScopedEditorPreviewWrites. An object with no world of its own (an entity not yet in
	 * the scene) counts with the world it is outered to. Always false off the game thread.
	 */
	ENTITY_API bool IsInEditorPreviewWrites(TNotNull<const UObject*> Object);
}

#endif // WITH_EDITOR
