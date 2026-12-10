// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphResources.h"
#include "SkeletalRenderPublic.h"

/**
 * Owner class for Mesh Deformer generated geometry.
 */
class FMeshDeformerGeometry
{
public:
	FMeshDeformerGeometry();
	
	/** Reset the stored data. */
	void Reset();

	/** Frame numbers can be 0 for a pose that never advanced, so this tests the buffers Reset() releases. */
	bool IsReset() const
	{
		return !Position.IsValid() && !PrevPosition.IsValid() && !Tangent.IsValid() && !Color.IsValid();
	}

	// Frame numbers of last update.
	uint32 PositionUpdatedFrame = 0;
	uint32 TangentUpdatedFrame = 0;
	uint32 ColorUpdatedFrame = 0;

	// Buffers containing deformed geometry data.
	TRefCountPtr<FRDGPooledBuffer> Position;
	TRefCountPtr<FRDGPooledBuffer> PrevPosition;
	TRefCountPtr<FRDGPooledBuffer> Tangent;
	TRefCountPtr<FRDGPooledBuffer> Color;
	// Shader resource views to the buffers.
	TRefCountPtr<FRHIShaderResourceView> PositionSRV;
	TRefCountPtr<FRHIShaderResourceView> PrevPositionSRV;
	TRefCountPtr<FRHIShaderResourceView> TangentSRV;
	TRefCountPtr<FRHIShaderResourceView> ColorSRV;
};
