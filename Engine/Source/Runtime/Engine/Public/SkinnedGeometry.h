// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphDefinitions.h"

/**
 * This frame's deformed vertices of a skeletal mesh LOD, read in place on the GPU through SkinnedGeometry.ush.
 * Vertex indices are relative to the LOD's vertex buffer; sections, indices and UVs come from the LOD's render data.
 */
struct FSkinnedGeometry
{
	enum class ESource : uint8
	{
		None = 0,
		SkinningCache = 1,
		MeshDeformer = 2
	};

	FRDGBufferSRVRef Vertices = nullptr;
	FRDGBufferSRVRef States = nullptr;
	FRDGBufferSRVRef Positions = nullptr;
	FRDGBufferSRVRef PreviousPositions = nullptr;
	FRDGBufferSRVRef Tangents = nullptr;

	uint32 InstanceId = 0;
	uint32 VertexFactoryFlags = 0;
	uint32 NumInstanceStates = 0;
	int32 LODIndex = INDEX_NONE;

	ESource Source = ESource::None;

	bool IsValid() const
	{
		return Source != ESource::None;
	}

	bool HasTangents() const
	{
		return Source == ESource::SkinningCache || Tangents != nullptr;
	}
};
