// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracingCompactedSizeShader.h"

#if RHI_RAYTRACING

IMPLEMENT_GLOBAL_SHADER(FRayTracingCompactedSizeCS, "/Engine/Private/RayTracing/RayTracingCompactedSize.usf", "MainCS", SF_Compute);

#endif // RHI_RAYTRACING
