// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RayTracingCompactedSizeShader.h"

#if RHI_RAYTRACING

IMPLEMENT_GLOBAL_SHADER(FRayTracingCompactedSizeCS, "/Engine/Private/RayTracing/RayTracingCompactedSize.usf", "MainCS", SF_Compute);

#endif // RHI_RAYTRACING
