// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkinningCacheVertexFactory.h"
#include "SkinningCacheDefinitions.h"

void FSkinningCacheVertexFactory::SetSkinningCacheDrawLayout(uint32 NumVertices)
{
	UniformFlags = PackSkinningCacheVertexFactoryFlags(Align(NumVertices * SKINNING_CACHE_VERTEX_BYTES, SKINNING_CACHE_ENTRY_ALIGNMENT));
}

bool FSkinningCacheVertexFactory::IsSkinningCacheDraw(const FVertexFactory* VertexFactory)
{
	return VertexFactory->GetType() == &FLocalVertexFactory::StaticType
		&& (static_cast<const FLocalVertexFactory*>(VertexFactory)->GetUniformFlags() & uint32(ELocalVertexFactoryFlags::SkinningCache)) != 0;
}
