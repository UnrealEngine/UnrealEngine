// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Matrix.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectionPixelSpace.h"

namespace UE::Geometry
{

struct FDynamicMeshSelectionTriangleVisibilityInputs
{
	FMatrix LocalToWorld = FMatrix::Identity;
	FMatrix44f LocalToClip = FMatrix44f::Identity;

	FDynamicMeshSelectionPixelSpace PixelSpace;
};

struct FDynamicMeshSelectionVisibilityBuffer
{
	FRDGTextureRef TriangleIndex = nullptr;
	FRDGTextureRef Depth = nullptr;

	FMatrix44f LocalToClip = FMatrix44f::Identity;

	FDynamicMeshSelectionPixelSpace PixelSpace;

	bool IsValid() const
	{
		return TriangleIndex != nullptr && Depth != nullptr && PixelSpace.IsValid();
	}
};

FDynamicMeshSelectionVisibilityBuffer AddDynamicMeshSelectionTriangleVisibilityPass(
	FRDGBuilder& GraphBuilder, const FDynamicMeshSelectionTriangleVisibilityInputs& Inputs, FRDGBufferRef TrianglePositions);

}
