// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "UObject/NameTypes.h"

#define UE_API RENDERASSETS_API

class FVertexFactory;
struct FStaticMeshDataType;

/** The position, tangent and texture coordinate, and color vertex buffers of a mesh. */
struct FStaticMeshVertexBuffers
{
	/** The buffer containing vertex data. */
	FStaticMeshVertexBuffer StaticMeshVertexBuffer;

	/** The buffer containing the position vertex data. */
	FPositionVertexBuffer PositionVertexBuffer;

	/** The buffer containing the vertex color data. */
	FColorVertexBuffer ColorVertexBuffer;

	/** Binds the three buffers to a vertex factory's stream data. With bOverrideColorVertexBuffer, binds the default color buffer with a stride for a per-component override. */
	UE_API void InitComponentVF(const FVertexFactory* VertexFactory, int32 LightMapCoordinateIndex, bool bOverrideColorVertexBuffer, FStaticMeshDataType& OutData) const;

	void SetOwnerName(FName OwnerName)
	{
#if RHI_ENABLE_RESOURCE_INFO
		PositionVertexBuffer.SetOwnerName(OwnerName);
		StaticMeshVertexBuffer.SetOwnerName(OwnerName);
		ColorVertexBuffer.SetOwnerName(OwnerName);
#endif
	}
};

#undef UE_API
