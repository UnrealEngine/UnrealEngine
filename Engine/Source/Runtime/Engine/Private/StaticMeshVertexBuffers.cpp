// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StaticMeshVertexBuffers.h"

#include "DynamicMeshBuilder.h"
#include "Model.h"
#include "ModelVertexBuffers.h"
#include "RenderingThread.h"

static inline void InitOrUpdateResource(FRHICommandListBase& RHICmdList, FRenderResource* Resource)
{
	if (!Resource->IsInitialized())
	{
		Resource->InitResource(RHICmdList);
	}
	else
	{
		Resource->UpdateRHI(RHICmdList);
	}
}

void InitModelBuffers(FStaticMeshVertexBuffers& Buffers, TArray<FModelVertex>& Vertices)
{
	FPositionVertexBuffer& PositionVertexBuffer = Buffers.PositionVertexBuffer;
	FStaticMeshVertexBuffer& StaticMeshVertexBuffer = Buffers.StaticMeshVertexBuffer;

	if (Vertices.Num())
	{
		PositionVertexBuffer.Init(Vertices.Num());
		StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
		StaticMeshVertexBuffer.Init(Vertices.Num(), 2);

		for (int32 i = 0; i < Vertices.Num(); i++)
		{
			const FModelVertex& Vertex = Vertices[i];

			PositionVertexBuffer.VertexPosition(i) = Vertex.Position;
			StaticMeshVertexBuffer.SetVertexTangents(i, Vertex.TangentX, Vertex.GetTangentY(), Vertex.TangentZ);
			StaticMeshVertexBuffer.SetVertexUV(i, 0, Vertex.TexCoord);
			StaticMeshVertexBuffer.SetVertexUV(i, 1, Vertex.ShadowTexCoord);
		}
	}
	else
	{
		PositionVertexBuffer.Init(1);
		StaticMeshVertexBuffer.Init(1, 2);

		PositionVertexBuffer.VertexPosition(0) = FVector3f(0, 0, 0);
		StaticMeshVertexBuffer.SetVertexTangents(0, FVector3f(1, 0, 0), FVector3f(0, 1, 0), FVector3f(0, 0, 1));
		StaticMeshVertexBuffer.SetVertexUV(0, 0, FVector2f(0, 0));
		StaticMeshVertexBuffer.SetVertexUV(0, 1, FVector2f(0, 0));
	}
}

void InitModelVF(FStaticMeshVertexBuffers& Buffers, FLocalVertexFactory* VertexFactory)
{
	ENQUEUE_RENDER_COMMAND(StaticMeshVertexBuffersInitModelVF)([&Buffers, VertexFactory](FRHICommandListBase& RHICmdList)
	{
		check(Buffers.PositionVertexBuffer.IsInitialized());
		check(Buffers.StaticMeshVertexBuffer.IsInitialized());

		FLocalVertexFactory::FDataType Data;
		Buffers.PositionVertexBuffer.BindPositionVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(VertexFactory, Data, 1);
		FColorVertexBuffer::BindDefaultColorVertexBuffer(VertexFactory, Data, FColorVertexBuffer::NullBindStride::ZeroForDefaultBufferBind);
		VertexFactory->SetData(RHICmdList, Data);

		InitOrUpdateResource(RHICmdList, VertexFactory);
	});
}

namespace UE::StaticMeshVertexBuffers::Private
{

void InitWithDummyData(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase* RHICmdList, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, uint32 NumVerticies, uint32 NumTexCoords, uint32 LightMapIndex)
{
	check(NumVerticies);
	check(NumTexCoords < MAX_STATIC_TEXCOORDS && NumTexCoords > 0);
	check(LightMapIndex < NumTexCoords);

	Buffers.PositionVertexBuffer.Init(NumVerticies);
	Buffers.StaticMeshVertexBuffer.Init(NumVerticies, NumTexCoords);
	Buffers.ColorVertexBuffer.Init(NumVerticies);

	auto Lambda = [&Buffers, VertexFactory, LightMapIndex](FRHICommandListBase& RHICmdList)
	{
		InitOrUpdateResource(RHICmdList, &Buffers.PositionVertexBuffer);
		InitOrUpdateResource(RHICmdList, &Buffers.StaticMeshVertexBuffer);
		InitOrUpdateResource(RHICmdList, &Buffers.ColorVertexBuffer);

		FLocalVertexFactory::FDataType Data;
		Buffers.PositionVertexBuffer.BindPositionVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(VertexFactory, Data, LightMapIndex);
		Buffers.ColorVertexBuffer.BindColorVertexBuffer(VertexFactory, Data);
		VertexFactory->SetData(RHICmdList, Data);

		InitOrUpdateResource(RHICmdList, VertexFactory);
	};

	if (RHICmdList)
	{
		Lambda(*RHICmdList);
	}
	else
	{
		ENQUEUE_RENDER_COMMAND(StaticMeshVertexBuffersInitWithDummyData)(RenderCommandPipe, MoveTemp(Lambda));
	}
}

void InitFromDynamicVertex(FStaticMeshVertexBuffers& Buffers, FRHICommandListBase* RHICmdList, FRenderCommandPipe* RenderCommandPipe, FLocalVertexFactory* VertexFactory, TArray<FDynamicMeshVertex>& Vertices, uint32 NumTexCoords, uint32 LightMapIndex)
{
	check(NumTexCoords < MAX_STATIC_TEXCOORDS && NumTexCoords > 0);
	check(LightMapIndex < NumTexCoords);

	FPositionVertexBuffer& PositionVertexBuffer = Buffers.PositionVertexBuffer;
	FStaticMeshVertexBuffer& StaticMeshVertexBuffer = Buffers.StaticMeshVertexBuffer;
	FColorVertexBuffer& ColorVertexBuffer = Buffers.ColorVertexBuffer;

	if (Vertices.Num())
	{
		PositionVertexBuffer.Init(Vertices.Num());
		StaticMeshVertexBuffer.Init(Vertices.Num(), NumTexCoords);
		ColorVertexBuffer.Init(Vertices.Num());

		for (int32 i = 0; i < Vertices.Num(); i++)
		{
			const FDynamicMeshVertex& Vertex = Vertices[i];

			PositionVertexBuffer.VertexPosition(i) = Vertex.Position;
			StaticMeshVertexBuffer.SetVertexTangents(i, Vertex.TangentX.ToFVector3f(), Vertex.GetTangentY(), Vertex.TangentZ.ToFVector3f());
			for (uint32 j = 0; j < NumTexCoords; j++)
			{
				StaticMeshVertexBuffer.SetVertexUV(i, j, Vertex.TextureCoordinate[j]);
			}
			ColorVertexBuffer.VertexColor(i) = Vertex.Color;
		}
	}
	else
	{
		PositionVertexBuffer.Init(1);
		StaticMeshVertexBuffer.Init(1, 1);
		ColorVertexBuffer.Init(1);

		PositionVertexBuffer.VertexPosition(0) = FVector3f(0, 0, 0);
		StaticMeshVertexBuffer.SetVertexTangents(0, FVector3f(1, 0, 0), FVector3f(0, 1, 0), FVector3f(0, 0, 1));
		StaticMeshVertexBuffer.SetVertexUV(0, 0, FVector2f(0, 0));
		ColorVertexBuffer.VertexColor(0) = FColor(1,1,1,1);
		NumTexCoords = 1;
		LightMapIndex = 0;
	}

	auto Lambda = [&Buffers, VertexFactory, LightMapIndex](FRHICommandListBase& RHICmdList)
	{
		InitOrUpdateResource(RHICmdList, &Buffers.PositionVertexBuffer);
		InitOrUpdateResource(RHICmdList, &Buffers.StaticMeshVertexBuffer);
		InitOrUpdateResource(RHICmdList, &Buffers.ColorVertexBuffer);

		FLocalVertexFactory::FDataType Data;
		Buffers.PositionVertexBuffer.BindPositionVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(VertexFactory, Data);
		Buffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(VertexFactory, Data, LightMapIndex);
		Buffers.ColorVertexBuffer.BindColorVertexBuffer(VertexFactory, Data);
		VertexFactory->SetData(RHICmdList, Data);

		InitOrUpdateResource(RHICmdList, VertexFactory);
	};

	if (RHICmdList)
	{
		Lambda(*RHICmdList);
	}
	else
	{
		ENQUEUE_RENDER_COMMAND(StaticMeshVertexBuffersInitFromDynamicVertex)(RenderCommandPipe, MoveTemp(Lambda));
	}
}

} // namespace UE::StaticMeshVertexBuffers::Private
