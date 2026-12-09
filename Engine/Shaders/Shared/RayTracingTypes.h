// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/*================================================================================================
	RayTracingTypes.h: used in ray tracing shaders and C++ code to define common types
	!!! Changing this file requires recompilation of the engine !!!
=================================================================================================*/

#include "HLSLStaticAssert.h"

#ifdef __cplusplus
#include "HLSLTypeAliases.h"
#include "Math/Matrix.h"

namespace UE::HLSL
{
#endif

struct FRayTracingInstanceDescriptor
{
	uint GPUSceneInstanceOrTransformIndex;
	uint OutputDescriptorIndex;
	uint AccelerationStructureIndex;
	uint InstanceId;
	uint InstanceMaskAndFlags;
	uint InstanceContributionToHitGroupIndex;
	uint SceneInstanceIndex;
};

// A cached instance's TLAS instance data, kept on the GPU and only uploaded when the instance changes.
// The user data of every cached instance increments per transform, so that isn't stored.
struct FRayTracingPersistentInstanceRecord
{
	uint GPUSceneInstanceIndex;
	uint GeometrySlot;
	// Instance id in bits 0-23, instance mask in bits 24-31.
	uint InstanceIdAndMask;
	// InstanceContributionToHitGroupIndex in bits 0-23, ERayTracingInstanceFlags with the ERayTracingInstanceFlagModifiers applied in bits 24-31.
	uint HitGroupIndexAndFlags;
};
HLSL_STATIC_ASSERT(sizeof(FRayTracingPersistentInstanceRecord) == 16, "Persistent instance records are loaded as one 16 byte element");

// Set in FRayTracingPersistentInstanceGroup::BaseOutputIndex for an RLE group.
#define RAY_TRACING_PERSISTENT_GROUP_RLE (1u << 31)

// Visible persistent records handled by one GRayTracingInstanceGroupSize thread group.
// Regular: thread T handles record RecordIndex + T if bit T of the 64-bit mask is set, writing the TLAS instance
// BaseOutputIndex + (number of mask bits below T).
// RLE (RAY_TRACING_PERSISTENT_GROUP_RLE in BaseOutputIndex): the single multi-transform record RecordIndex, with
// MaskLo = first transform and MaskHi = number of transforms (at most GRayTracingInstanceGroupSize).
struct FRayTracingPersistentInstanceGroup
{
	uint RecordIndex;
	uint BaseOutputIndex;
	uint MaskLo;
	uint MaskHi;
};
HLSL_STATIC_ASSERT(sizeof(FRayTracingPersistentInstanceGroup) == 16, "Persistent instance groups are loaded as one 16 byte element");

struct FPathTracingLight
{
	float3  TranslatedWorldPosition;
	float3  Normal;
	float3  Tangent;
	float3  Color;
	float2  Dimensions; // Radius,Length or RectWidth,RectHeight or Sin(Angle/2),0 depending on light type
	float2  Shaping;    // Barndoor controls for RectLights, Cone angles for spot lights
	uint    DiffuseSpecularScale;
	float   IndirectLightingScale;
	float   Attenuation;
	float   FalloffExponent; // for non-inverse square decay lights only
	float   VolumetricScatteringIntensity;  // scale for volume contributions
	float   IESAtlasIndex;
	uint    Flags; // see defines PATHTRACER_FLAG_*
	uint    MissShaderIndex;  // used to implement light functions
	float2  RectLightAtlasUVScale;  // Rect. light atlas UV transformation
	float2  RectLightAtlasUVOffset; // Rect. light atlas UV transformation
	float3  CameraColorScale; // Tinting factor for camera rays only
	uint    Padding;
};
HLSL_STATIC_ASSERT(sizeof(FPathTracingLight) == 128, "Path tracing light structure should be kept as small as possible");

struct FPathTracingPackedPathState
{
	uint      RandSeqSampleIndex;
	uint      RandSeqSampleSeed;
	float3    RayOrigin;
	float3    RayDirection;
	float3    PathThroughput;
	uint2     PackedRoughnessSigma;
	uint2     PackedScatterPhase;
};
HLSL_STATIC_ASSERT(sizeof(FPathTracingPackedPathState) == 60, "Packed Path State size should be minimized");

struct FRayTracingDecal
{
	float3 		TranslatedBoundMin;
	uint   		Pad0; // keep structure aligned
	float3 		TranslatedBoundMax;
	uint   		CallableSlotIndex;
	float4x4	TranslatedWorldToDecal;
};
HLSL_STATIC_ASSERT(sizeof(FRayTracingDecal) == 96, "Ray tracing decal structure should be aligned to 32 bytes for optimal access on the GPU");

/** A projected decal of the path tracer decal list, resolved from GPUScene for one view. Read by the decal callable shaders. */
struct FRayTracingDecalRecord
{
	float4x4	TranslatedWorldToDecal;
	float4x4	DecalToWorld; // relative to PositionHigh
	float3		PositionHigh;
	float		ScreenSizeFade; // zero when the decal draws nothing in the view
	float3		InvNonUniformScale;
	float		LifetimeOpacity;
	float4		Color;
};
// Byte address buffer stride of the records, sizeof() is only reliable in shaders compiled as HLSL 2021.
#define RAY_TRACING_DECAL_RECORD_SIZE 176
HLSL_STATIC_ASSERT(sizeof(FRayTracingDecalRecord) == RAY_TRACING_DECAL_RECORD_SIZE, "RAY_TRACING_DECAL_RECORD_SIZE must match FRayTracingDecalRecord");

#ifdef __cplusplus
} // namespace UE::HLSL

using FRayTracingInstanceDescriptor = UE::HLSL::FRayTracingInstanceDescriptor;
using FRayTracingPersistentInstanceRecord = UE::HLSL::FRayTracingPersistentInstanceRecord;
using FRayTracingPersistentInstanceGroup = UE::HLSL::FRayTracingPersistentInstanceGroup;
using FPathTracingLight = UE::HLSL::FPathTracingLight;
using FPathTracingPackedPathState = UE::HLSL::FPathTracingPackedPathState;
using FRayTracingDecal = UE::HLSL::FRayTracingDecal;
using FRayTracingDecalRecord = UE::HLSL::FRayTracingDecalRecord;

#endif
