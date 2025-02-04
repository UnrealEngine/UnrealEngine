// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FMeshDescription;

struct ENGINE_API FMeshDeformerGeometryReadbackRequest
{
	~FMeshDeformerGeometryReadbackRequest();

	TFunction<void(const FMeshDescription&)> MeshDescriptionCallback_AnyThread;
	bool bHandled = false;
};