// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderResource.h"

namespace Nanite
{

struct FResources;
class FVertexFactoryResource;

extern ENGINE_API TGlobalResource<FVertexFactoryResource> GVertexFactoryResource;
extern ENGINE_API int32 GEnableNaniteMaterialOverrides;

enum class ERayTracingMode : uint8
{
	Fallback = 0u,
	StreamOut = 1u,
	CLAS = 2u,
};

ENGINE_API ERayTracingMode GetRayTracingMode();

/** Whether Nanite skinned meshes are ray traced from their Nanite data rather than from a fallback mesh. */
ENGINE_API bool UsesNaniteRayTracingForSkinnedMeshes();

ENGINE_API bool GetSupportsCustomDepthRendering();

}