// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

struct FGuid;

/**
 * Custom serialization version for assets and classes in the PVE.
 * Entries are append-only, and each feature needs its own.
 */
struct FPVCustomVersion
{
	enum Type
	{
		// Before any version changes were made in the plugin
		BeforeCustomVersionWasAdded = 0,

		// Gates the PostLoad migrations on the Graft and Foliage Palette nodes
		PaletteDeprecationsVersionGated = 1,

		// Gates the PostLoad migrations on Mesh LODs.
		MesherLODArray = 2,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	PROCEDURALVEGETATION_API const static FGuid GUID;

private:
	FPVCustomVersion() {}
};
