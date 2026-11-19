// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

namespace UE::Mutable::Private
{
class FMesh;

/**
 * Bake the SkinWeightProfile with the given name into the skin weights of the mesh and discard the profile.
 * Vertices not overridden by the profile keep their skin weights.
 * @return true if the mesh had the profile.
 */
extern bool MeshBakeSkinWeightProfileInline(FMesh* Mesh, FName ProfileName);

}
