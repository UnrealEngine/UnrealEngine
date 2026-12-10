// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/StaticMeshVertexBuffers.h"

#include "Components.h"

void FStaticMeshVertexBuffers::InitComponentVF(const FVertexFactory* VertexFactory, int32 LightMapCoordinateIndex, bool bOverrideColorVertexBuffer, FStaticMeshDataType& OutData) const
{
	PositionVertexBuffer.BindPositionVertexBuffer(VertexFactory, OutData);
	StaticMeshVertexBuffer.BindTangentVertexBuffer(VertexFactory, OutData);
	StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(VertexFactory, OutData);
	StaticMeshVertexBuffer.BindLightMapVertexBuffer(VertexFactory, OutData, LightMapCoordinateIndex);
	if (bOverrideColorVertexBuffer)
	{
		FColorVertexBuffer::BindDefaultColorVertexBuffer(VertexFactory, OutData, FColorVertexBuffer::NullBindStride::FColorSizeForComponentOverride);
	}
	else
	{
		ColorVertexBuffer.BindColorVertexBuffer(VertexFactory, OutData);
	}
}
