// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API RENDERASSETS_API

/** Which sections of a skeletal mesh keep the list of their duplicated vertices, which the skin cache uses to recompute tangents. */
class FSkinDuplicatedVerticesSettings
{
public:
	/**
	 * r.SkinCache.StoreDuplicatedVerticesForRecomputeTangents, which is read-only and part of the derived data key.
	 * @return whether every section keeps the list, and not only the sections that recompute tangents
	 */
	static UE_API bool StoreForAllSections();
};

#undef UE_API
