// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace VEUV
{
	struct FMesh
	{
		/** All vertices, assumed all used */
		TArray<FVector3f> Vertices;
		
		/** Normals, used for complexity field heuristics */
		TArray<FVector3f> Normals;
		
		/** All triangles */
		TArray<FInt32Vector3> Faces;
	};
}
