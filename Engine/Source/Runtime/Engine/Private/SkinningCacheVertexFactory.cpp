// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheVertexFactory.h"
#include "Rendering/ColorVertexBuffer.h"
#include "StaticMeshVertexData.h"
#include "StaticMeshResources.h"
#include "SkinningCacheDefinitions.h"

TUniquePtr<FSkinningCacheVertexFactory> FSkinningCacheVertexFactory::Create(
	FRHICommandListBase& RHICmdList,
	ERHIFeatureLevel::Type FeatureLevel,
	const char* DebugName,
	const FStaticMeshVertexBuffers& StaticVertexBuffers,
	const FColorVertexBuffer* ColorVertexBuffer)
{
	TUniquePtr<FSkinningCacheVertexFactory> VertexFactory = MakeUnique<FSkinningCacheVertexFactory>(FeatureLevel, DebugName);

	FDataType Data;
	StaticVertexBuffers.PositionVertexBuffer.BindPositionVertexBuffer(VertexFactory.Get(), Data);
	StaticVertexBuffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(VertexFactory.Get(), Data);
	StaticVertexBuffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(VertexFactory.Get(), Data);
	StaticVertexBuffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(VertexFactory.Get(), Data, 0);

	if (ColorVertexBuffer)
	{
		ColorVertexBuffer->BindColorVertexBuffer(VertexFactory.Get(), Data);
	}

	const bool bHasHighPrecisionTangents = StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
	const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(StaticVertexBuffers.PositionVertexBuffer.GetNumVertices(), bHasHighPrecisionTangents);
	VertexFactory->UniformFlags = UE::HLSL::PackSkinningCacheVertexFactoryFlags(NumPoseBytes, bHasHighPrecisionTangents);
	VertexFactory->SetData(RHICmdList, Data);
	VertexFactory->InitResource(RHICmdList);
	return VertexFactory;
}

bool FSkinningCacheVertexFactory::IsSkinningCacheDraw(const FVertexFactory* VertexFactory)
{
	return VertexFactory->GetType() == &FLocalVertexFactory::StaticType
		&& (static_cast<const FLocalVertexFactory*>(VertexFactory)->GetUniformFlags() & uint32(ELocalVertexFactoryFlags::SkinningCache)) != 0;
}
