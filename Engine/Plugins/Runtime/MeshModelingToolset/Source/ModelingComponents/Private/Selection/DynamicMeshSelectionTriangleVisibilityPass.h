// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectionPixelSpace.h"

namespace UE::Geometry
{

struct FDynamicMeshSelectionTriangleVisibilityInputs
{
	FMatrix LocalToWorld = FMatrix::Identity;
	FMatrix44f LocalToClip = FMatrix44f::Identity;

	FVector3f LocalViewOrigin = FVector3f::ZeroVector;
	FVector3f LocalViewDirection = FVector3f::ForwardVector;
	bool bPerspective = true;

	FDynamicMeshSelectionPixelSpace PixelSpace;
};

struct FDynamicMeshSelectionVisibilityBuffer
{
	FRDGTextureRef TriangleIndex = nullptr;
	FRDGTextureRef Depth = nullptr;
	FRDGTextureRef DepthGradient = nullptr;
	FRDGBufferRef TrianglePositions = nullptr;

	FMatrix44f LocalToClip = FMatrix44f::Identity;

	FVector3f LocalViewOrigin = FVector3f::ZeroVector;
	FVector3f LocalViewDirection = FVector3f::ForwardVector;
	bool bPerspective = true;

	FDynamicMeshSelectionPixelSpace PixelSpace;

	bool IsValid() const
	{
		return TriangleIndex != nullptr && Depth != nullptr && DepthGradient != nullptr && TrianglePositions != nullptr
			&& PixelSpace.IsValid();
	}
};

FDynamicMeshSelectionVisibilityBuffer AddDynamicMeshSelectionTriangleVisibilityPass(
	FRDGBuilder& InOutGraphBuilder, const FDynamicMeshSelectionTriangleVisibilityInputs& InVisibilityInputs, FRDGBufferRef InTrianglePositions);

FDynamicMeshSelectableOcclusionParameters GetDynamicMeshSelectableOcclusionParameters(
	FRDGBuilder& InOutGraphBuilder, const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer);

}
