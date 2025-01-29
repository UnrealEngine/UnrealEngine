// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

class FRayTracingGeometry;

/** 
* Interface for dynamic raytracing geometry update requests
*/
class IRayTracingDynamicGeometryUpdateManager
{
public:

	virtual ~IRayTracingDynamicGeometryUpdateManager() {}

	/** Add a pending update */
	virtual void AddGeometryToUpdate(FRayTracingGeometry* RayTracingGeometry) = 0;

	/** Remove a pending RayTracingGeometry from update */
	virtual void RemoveGeometryToUpdate(FRayTracingGeometry* RayTracingGeometry) = 0;	
};

#endif // RHI_RAYTRACING