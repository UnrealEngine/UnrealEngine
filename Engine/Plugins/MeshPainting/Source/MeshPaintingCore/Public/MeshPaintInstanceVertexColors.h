// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Color.h"

#define UE_API MESHPAINTINGCORE_API

class UStaticMeshComponent;

namespace UE::MeshPaintingCore
{
	/**
	 * Replaces the component's per instance vertex colors: InLOD0Colors on LOD 0 by vertex index, remapped onto the other
	 * LODs from LOD 0. Records undo inside an open transaction.
	 * @return False, and nothing changes, without a mesh or when the color count isn't the LOD 0 vertex count.
	 */
	UE_API bool SetInstanceVertexColors(UStaticMeshComponent& InOutComponent, TConstArrayView<FColor> InLOD0Colors);
}

#undef UE_API
