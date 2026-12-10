// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "LocalVertexFactory.h"
#include "Rendering/StaticMeshVertexBuffers.h"
#include "RenderResource.h"
#include "RHIFwd.h"

class FRHICommandListBase;
class FRenderCommandPipe;

struct FDynamicMeshVertex;

// Fill FStaticMeshVertexBuffers and set up a local vertex factory on them, on the given command list,
// else on the rendering thread through the given pipe, else on the rendering thread.

namespace UE::StaticMeshVertexBuffers::Private
{
	ENGINE_API void InitWithDummyData(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase* RHICmdList, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, uint32 NumVertices, uint32 NumTexCoords, uint32 LightMapIndex);
	ENGINE_API void InitFromDynamicVertex(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase* RHICmdList, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, TArray<FDynamicMeshVertex>& Vertices, uint32 NumTexCoords, uint32 LightMapIndex);
}

inline void InitWithDummyData(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase& RHICmdList, FLocalVertexFactory* VertexFactory, uint32 NumVertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitWithDummyData(Buffers, &RHICmdList, nullptr, VertexFactory, NumVertices, NumTexCoords, LightMapIndex);
}

inline void InitWithDummyData(FStaticMeshVertexBuffers& Buffers, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, uint32 NumVertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitWithDummyData(Buffers, nullptr, RenderCommandPipe, VertexFactory, NumVertices, NumTexCoords, LightMapIndex);
}

inline void InitWithDummyData(FStaticMeshVertexBuffers& Buffers, FLocalVertexFactory* VertexFactory, uint32 NumVertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitWithDummyData(Buffers, nullptr, nullptr, VertexFactory, NumVertices, NumTexCoords, LightMapIndex);
}

inline void InitFromDynamicVertex(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase& RHICmdList, FLocalVertexFactory* VertexFactory, TArray<FDynamicMeshVertex>& Vertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitFromDynamicVertex(Buffers, &RHICmdList, nullptr, VertexFactory, Vertices, NumTexCoords, LightMapIndex);
}

inline void InitFromDynamicVertex(FStaticMeshVertexBuffers& Buffers, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, TArray<FDynamicMeshVertex>& Vertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitFromDynamicVertex(Buffers, nullptr, RenderCommandPipe, VertexFactory, Vertices, NumTexCoords, LightMapIndex);
}

inline void InitFromDynamicVertex(FStaticMeshVertexBuffers& Buffers, FLocalVertexFactory* VertexFactory, TArray<FDynamicMeshVertex>& Vertices, uint32 NumTexCoords = 1, uint32 LightMapIndex = 0)
{
	UE::StaticMeshVertexBuffers::Private::InitFromDynamicVertex(Buffers, nullptr, nullptr, VertexFactory, Vertices, NumTexCoords, LightMapIndex);
}
