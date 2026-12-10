// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace verse::AssetReflectionCache
{
	/**
	 * Waits until every queued asset reflection cache write has been put in the DDC. The cache flushes itself when a cook
	 * finishes and before the engine exits; call this from jobs that end without either. Call on the game thread.
	 */
	VERSEASSETS_API void Flush();
}
