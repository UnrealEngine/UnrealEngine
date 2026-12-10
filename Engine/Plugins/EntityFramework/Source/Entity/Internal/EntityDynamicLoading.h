// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Dynamic loading of external entities
 */

#include "Misc/NotNull.h"

#if WITH_EDITOR

namespace verse { class entity; }

namespace UE::SceneGraphAPI
{
	/**
	 * Loads the external entities of Entity and its descendants that are not in memory, outside of the transaction. Call it before an edit
	 * that moves or deletes their files modifies their owners, so the undo state of the owners includes them.
	 */
	ENTITY_API void EnsureExternalEntitiesLoaded(TNotNull<verse::entity*> Entity);
}

#endif // WITH_EDITOR
