// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"

class FPVLightDetectionCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPVLightDetectionCS);
	SHADER_USE_PARAMETER_STRUCT(FPVLightDetectionCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
	SHADER_PARAMETER(uint32, NumCollisionData)
	SHADER_PARAMETER(uint32, MaxBounce)
	SHADER_PARAMETER(uint32, NumMeshTransforms)
	SHADER_PARAMETER(uint32, NumVertices)
	SHADER_PARAMETER(uint32, NumIndices)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<PVCollisionCylinder>, CollisionData)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector3f>, Rays)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<PVRaycastOrigin>, RaycastOrigins)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector3f>, ColliderMeshVertices)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint32>, ColliderMeshIndices)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FPVMeshTransformData>, MeshTransforms)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<PVLightDetectionData>, LightDetectionData)
	END_SHADER_PARAMETER_STRUCT()
};

class FPVLightVectorCalculationCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPVLightVectorCalculationCS);
	SHADER_USE_PARAMETER_STRUCT(FPVLightVectorCalculationCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
	SHADER_PARAMETER(uint32, MaxBounce)
	SHADER_PARAMETER(uint32, NumRays)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<PVLightDetectionData>, LightDetectionData)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector3f>, Rays)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<PVPointLightVectorData>, PointLightVectorData)
	END_SHADER_PARAMETER_STRUCT()
};


