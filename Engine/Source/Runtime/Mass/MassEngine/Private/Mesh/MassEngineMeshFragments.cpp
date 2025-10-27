// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassEngineMeshFragments.h"

FMassStaticMeshFragment::FMassStaticMeshFragment(TNotNull<const UStaticMesh*> InMesh)
	: Mesh(InMesh)
{
}
