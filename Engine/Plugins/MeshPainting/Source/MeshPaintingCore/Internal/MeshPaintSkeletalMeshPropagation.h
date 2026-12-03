// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API MESHPAINTINGCORE_API

class USkeletalMesh;

namespace UE::MeshPaintingCore
{
	/** Copies the painted render data vertex colors of a skeletal mesh LOD back to its imported model, so they survive a rebuild. */
	UE_API void PropagateVertexPaintToSkeletalMesh(USkeletalMesh* InSkeletalMesh, const int32 InLODIndex);
}

#undef UE_API
