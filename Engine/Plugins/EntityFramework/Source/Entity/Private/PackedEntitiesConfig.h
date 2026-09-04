// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA
namespace UE::EntityPacking
{
	/** Entity.PackedEntities.EnableOnSave - Enables packing candidate owned entities into PackedEntities at interactive editor save time (never during cooking). Disabled by default. */
	bool IsPackOnSaveEnabled();

	/** Entity.PackedEntities.RemoveSourceOnPack - When packing runs, remove the packed source entities from OwnedEntities (restored after the save completes). Disabled by default. */
	bool ShouldRemoveSourceEntitiesOnPack();

	/** Entity.PackedEntities.SkipUnpackOnLoad - Skips automatically unpacking PackedEntities back into OwnedEntities at load time. Disabled by default. */
	bool ShouldSkipUnpackOnLoad();

	/** Entity.PackedEntities.ValidateUnpackOnLoad - At load time, verifies each entity reconstructed by the real unpack against the packed manifest data it was built from. Forces a synchronous mesh load per group to do so, so it's off by default despite the rest of unpacking being lazy. No-op if SkipUnpackOnLoad is enabled. Disabled by default. */
	bool ShouldValidateUnpackOnLoad();

	/** Entity.PackedEntities.StatsOnlyOnSave - At save time, analyzes and logs packing candidates without writing PackedEntities or mutating OwnedEntities. Disabled by default. */
	bool IsStatsOnlyOnSaveEnabled();
}
#endif // WITH_EDITORONLY_DATA
