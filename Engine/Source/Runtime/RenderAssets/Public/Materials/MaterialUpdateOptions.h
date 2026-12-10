// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** Options controlling what is done before/after a material is updated. */
struct EMaterialUpdateOptions
{
	enum Type
	{
		/** Reregister all components while updating the material. */
		ReregisterComponents = 0x1,
		/**
		 * Sync with the rendering thread. This is necessary when modifying a
		 * material exposed to the rendering thread. You may omit this flag if
		 * you have already flushed rendering commands.
		 */
		SyncWithRenderingThread = 0x02,
		/* Recreates only the render state for all components (mutually exclusive with ReregisterComponents) */
		RecreateRenderStates = 0x04,
		/** Skip recache of material instance permutations. Only safe to use if you know that no shader code or static switches are changing. */
		SkipRecacheStaticPermutations = 0x08,
		/**
		 * Skip updating static draw lists.
		 * Has no meaning if ReregisterComponents or RecreateRenderStates is set as it is already skipped.
		 * Only safe to use this if you know that no static draw lists could be using the material.
		*/
		SkipUpdateStaticDrawLists = 0x10,
		/** Default options: Recreate render state, sync with rendering thread. */
		Default = RecreateRenderStates | SyncWithRenderingThread,
	};
};
