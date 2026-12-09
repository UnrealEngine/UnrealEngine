// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PaperSpriteVertexBuffer.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RenderingThread.h"

//////////////////////////////////////////////////////////////////////////
// FPaperSpriteVertexBuffer

void FPaperSpriteVertexBuffer::SetDynamicUsage(bool bInDynamicUsage)
{
	bDynamicUsage = bInDynamicUsage;
}

static void WriteSpriteVertices(
	TConstArrayView<FPaperSpriteVertex> Vertices,
	TArrayView<FVector3f> OutPositions,
	TArrayView<FPackedNormal> OutTangents,
	TArrayView<FVector2f> OutTexCoords,
	TArrayView<FColor> OutColors,
	TArrayView<uint32> OutIndices)
{
	for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); VertexIndex++)
	{
		const FPaperSpriteVertex& Vertex = Vertices[VertexIndex];
		OutPositions[VertexIndex] = (FVector3f)Vertex.Position;
		OutTangents[2 * VertexIndex + 0] = Vertex.TangentX;
		OutTangents[2 * VertexIndex + 1] = Vertex.TangentZ;
		OutTexCoords[VertexIndex] = Vertex.TextureCoordinate[0];
		OutColors[VertexIndex] = Vertex.Color;
		OutIndices[VertexIndex] = VertexIndex;
	}
}

static FShaderResourceViewRHIRef CreateManualFetchSRV(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer, EPixelFormat Format)
{
	return RHICmdList.CreateShaderResourceView(
		Buffer,
		FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(Format));
}

void FPaperSpriteVertexBuffer::CreateBuffers(FRHICommandListBase& RHICmdList)
{
	//Make sure we don't have dangling buffers
	if (NumAllocatedVertices > 0)
	{
		ReleaseBuffers();
	}

	//The buffer will always be a shader resource, but they can be static/dynamic depending of the usage
	const EBufferUsageFlags Usage = EBufferUsageFlags::ShaderResource | (bDynamicUsage ? EBufferUsageFlags::Dynamic : EBufferUsageFlags::Static);
	NumAllocatedVertices = Vertices.Num();

	TRHIBufferInitializer<FVector3f> PositionInitializer = RHICmdList.CreateBufferInitializer(
		FRHIBufferCreateDesc::CreateVertex<FVector3f>(TEXT("PaperSpritePositionBuffer"), NumAllocatedVertices)
		.AddUsage(Usage)
		.DetermineInitialState()
		.SetInitActionInitializer());

	TRHIBufferInitializer<FPackedNormal> TangentInitializer = RHICmdList.CreateBufferInitializer(
		FRHIBufferCreateDesc::CreateVertex<FPackedNormal>(TEXT("PaperSpriteTangentBuffer"), NumAllocatedVertices * 2)
		.AddUsage(Usage)
		.DetermineInitialState()
		.SetInitActionInitializer());

	TRHIBufferInitializer<FVector2f> TexCoordInitializer = RHICmdList.CreateBufferInitializer(
		FRHIBufferCreateDesc::CreateVertex<FVector2f>(TEXT("PaperSpriteTexCoordBuffer"), NumAllocatedVertices)
		.AddUsage(Usage)
		.DetermineInitialState()
		.SetInitActionInitializer());

	TRHIBufferInitializer<FColor> ColorInitializer = RHICmdList.CreateBufferInitializer(
		FRHIBufferCreateDesc::CreateVertex<FColor>(TEXT("PaperSpriteColorBuffer"), NumAllocatedVertices)
		.AddUsage(Usage)
		.DetermineInitialState()
		.SetInitActionInitializer());

	TRHIBufferInitializer<uint32> IndexInitializer = RHICmdList.CreateBufferInitializer(
		FRHIBufferCreateDesc::CreateIndex<uint32>(TEXT("PaperSpriteIndexBuffer"), NumAllocatedVertices)
		.AddUsage(Usage)
		.DetermineInitialState()
		.SetInitActionInitializer());

	WriteSpriteVertices(
		Vertices,
		PositionInitializer.GetWriteView(),
		TangentInitializer.GetWriteView(),
		TexCoordInitializer.GetWriteView(),
		ColorInitializer.GetWriteView(),
		IndexInitializer.GetWriteView());

	PositionBuffer.VertexBufferRHI = PositionInitializer.Finalize();
	TangentBuffer.VertexBufferRHI = TangentInitializer.Finalize();
	TexCoordBuffer.VertexBufferRHI = TexCoordInitializer.Finalize();
	ColorBuffer.VertexBufferRHI = ColorInitializer.Finalize();
	IndexBuffer.IndexBufferRHI = IndexInitializer.Finalize();

	if (RHISupportsManualVertexFetch(GMaxRHIShaderPlatform))
	{
		PositionBufferSRV = CreateManualFetchSRV(RHICmdList, PositionBuffer.VertexBufferRHI, PF_R32_FLOAT);
		TangentBufferSRV = CreateManualFetchSRV(RHICmdList, TangentBuffer.VertexBufferRHI, PF_R8G8B8A8_SNORM);
		TexCoordBufferSRV = CreateManualFetchSRV(RHICmdList, TexCoordBuffer.VertexBufferRHI, PF_G32R32F);
		ColorBufferSRV = CreateManualFetchSRV(RHICmdList, ColorBuffer.VertexBufferRHI, PF_R8G8B8A8);
	}
}

void FPaperSpriteVertexBuffer::UpdateBuffers(FRHICommandListBase& RHICmdList)
{
	const int32 NumVertices = Vertices.Num();

	FVector3f* PositionBufferData = static_cast<FVector3f*>(RHICmdList.LockBuffer(PositionBuffer.VertexBufferRHI, 0, NumVertices * sizeof(FVector3f), RLM_WriteOnly));
	FPackedNormal* TangentBufferData = static_cast<FPackedNormal*>(RHICmdList.LockBuffer(TangentBuffer.VertexBufferRHI, 0, NumVertices * 2 * sizeof(FPackedNormal), RLM_WriteOnly));
	FVector2f* TexCoordBufferData = static_cast<FVector2f*>(RHICmdList.LockBuffer(TexCoordBuffer.VertexBufferRHI, 0, NumVertices * sizeof(FVector2f), RLM_WriteOnly));
	FColor* ColorBufferData = static_cast<FColor*>(RHICmdList.LockBuffer(ColorBuffer.VertexBufferRHI, 0, NumVertices * sizeof(FColor), RLM_WriteOnly));
	uint32* IndexBufferData = static_cast<uint32*>(RHICmdList.LockBuffer(IndexBuffer.IndexBufferRHI, 0, NumVertices * sizeof(uint32), RLM_WriteOnly));

	WriteSpriteVertices(
		Vertices,
		MakeArrayView(PositionBufferData, NumVertices),
		MakeArrayView(TangentBufferData, NumVertices * 2),
		MakeArrayView(TexCoordBufferData, NumVertices),
		MakeArrayView(ColorBufferData, NumVertices),
		MakeArrayView(IndexBufferData, NumVertices));

	RHICmdList.UnlockBuffer(PositionBuffer.VertexBufferRHI);
	RHICmdList.UnlockBuffer(TangentBuffer.VertexBufferRHI);
	RHICmdList.UnlockBuffer(TexCoordBuffer.VertexBufferRHI);
	RHICmdList.UnlockBuffer(ColorBuffer.VertexBufferRHI);
	RHICmdList.UnlockBuffer(IndexBuffer.IndexBufferRHI);
}

void FPaperSpriteVertexBuffer::ReleaseBuffers()
{
	PositionBuffer.ReleaseRHI();
	TangentBuffer.ReleaseRHI();
	TexCoordBuffer.ReleaseRHI();
	ColorBuffer.ReleaseRHI();
	IndexBuffer.ReleaseRHI();

	TangentBufferSRV.SafeRelease();
	TexCoordBufferSRV.SafeRelease();
	ColorBufferSRV.SafeRelease();
	PositionBufferSRV.SafeRelease();

	NumAllocatedVertices = 0;
}

void FPaperSpriteVertexBuffer::CommitVertexData(FRHICommandListBase& RHICmdList)
{
	if (Vertices.Num())
	{
		//Check if we have to accommodate the buffer size
		if (NumAllocatedVertices != Vertices.Num())
		{
			CreateBuffers(RHICmdList);
		}
		else
		{
			UpdateBuffers(RHICmdList);
		}

		//We clear the vertex data, as it isn't needed anymore
		Vertices.Empty();
	}
}

void FPaperSpriteVertexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
{
	//Automatically try to create the data and use it
	CommitVertexData(RHICmdList);
}

void FPaperSpriteVertexBuffer::ReleaseRHI()
{
	PositionBuffer.ReleaseRHI();
	TangentBuffer.ReleaseRHI();
	TexCoordBuffer.ReleaseRHI();
	ColorBuffer.ReleaseRHI();
	IndexBuffer.ReleaseRHI();

	TangentBufferSRV.SafeRelease();
	TexCoordBufferSRV.SafeRelease();
	ColorBufferSRV.SafeRelease();
	PositionBufferSRV.SafeRelease();
}

void FPaperSpriteVertexBuffer::InitResource(FRHICommandListBase& RHICmdList)
{
	FRenderResource::InitResource(RHICmdList);
	PositionBuffer.InitResource(RHICmdList);
	TangentBuffer.InitResource(RHICmdList);
	TexCoordBuffer.InitResource(RHICmdList);
	ColorBuffer.InitResource(RHICmdList);
	IndexBuffer.InitResource(RHICmdList);
}

void FPaperSpriteVertexBuffer::ReleaseResource()
{
	FRenderResource::ReleaseResource();
	PositionBuffer.ReleaseResource();
	TangentBuffer.ReleaseResource();
	TexCoordBuffer.ReleaseResource();
	ColorBuffer.ReleaseResource();
	IndexBuffer.ReleaseResource();
}

//////////////////////////////////////////////////////////////////////////
// FPaperSpriteVertexFactory

FPaperSpriteVertexFactory::FPaperSpriteVertexFactory(ERHIFeatureLevel::Type FeatureLevel)
	: FLocalVertexFactory(FeatureLevel, "FPaperSpriteVertexFactory")
{
}

void FPaperSpriteVertexFactory::Init(FRHICommandListBase& RHICmdList, const FPaperSpriteVertexBuffer* InVertexBuffer)
{
	FLocalVertexFactory::FDataType VertexData;
	VertexData.NumTexCoords = 1;

	//SRV setup
	VertexData.LightMapCoordinateIndex = 0;
	VertexData.TangentsSRV = InVertexBuffer->TangentBufferSRV;
	VertexData.TextureCoordinatesSRV = InVertexBuffer->TexCoordBufferSRV;
	VertexData.ColorComponentsSRV = InVertexBuffer->ColorBufferSRV;
	VertexData.PositionComponentSRV = InVertexBuffer->PositionBufferSRV;

	// Vertex Streams
	VertexData.PositionComponent = FVertexStreamComponent(&InVertexBuffer->PositionBuffer, 0, sizeof(FVector3f), VET_Float3, EVertexStreamUsage::Default);
	VertexData.TangentBasisComponents[0] = FVertexStreamComponent(&InVertexBuffer->TangentBuffer, 0, 2 * sizeof(FPackedNormal), VET_PackedNormal, EVertexStreamUsage::ManualFetch);
	VertexData.TangentBasisComponents[1] = FVertexStreamComponent(&InVertexBuffer->TangentBuffer, sizeof(FPackedNormal), 2 * sizeof(FPackedNormal), VET_PackedNormal, EVertexStreamUsage::ManualFetch);
	VertexData.ColorComponent = FVertexStreamComponent(&InVertexBuffer->ColorBuffer, 0, sizeof(FColor), VET_Color, EVertexStreamUsage::ManualFetch);
	VertexData.TextureCoordinates.Add(FVertexStreamComponent(&InVertexBuffer->TexCoordBuffer, 0, sizeof(FVector2f), VET_Float2, EVertexStreamUsage::ManualFetch));

	SetData(RHICmdList, VertexData);
	VertexBuffer = InVertexBuffer;

	InitResource(RHICmdList);
}
