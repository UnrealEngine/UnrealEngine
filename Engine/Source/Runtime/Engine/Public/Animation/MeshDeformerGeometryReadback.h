// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FMeshDescription;

struct ENGINE_API FMeshDeformerGeometryReadbackVertexDataArrays
{
	int32 LODIndex = INDEX_NONE;
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	TArray<FVector3f> Tangents;
	TArray<FVector4f> Colors;
};

struct ENGINE_API FMeshDeformerGeometryReadbackRequest
{
	~FMeshDeformerGeometryReadbackRequest();

	TFunction<void(const FMeshDescription&)> MeshDescriptionCallback_AnyThread;
	bool bMeshDescriptionHandled = false;
	
	TFunction<void(const FMeshDeformerGeometryReadbackVertexDataArrays&)> VertexDataArraysCallback_AnyThread;
	bool bVertexDataArraysHandled = false;
};