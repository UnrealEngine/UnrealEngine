// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#define DYNAMIC_WIND_INVALID_BONE_INDEX 65535

#define DYNAMIC_WIND_DIRECTIONALITY_SLICES 8

// Sentinel for FDynamicWindLeafPathNode::UnifiedBoneIndex (and FDynamicWindLeafPathHeader::RootUnifiedBoneIndex):
// the bone exists in the path for math purposes but has no unified slot, so its transform is not written.
#define DYNAMIC_WIND_INVALID_UNIFIED_BONE_INDEX 0x7FFFu

#ifdef __cplusplus
#include "HLSLTypeAliases.h"
#include "Math/Float16.h"
namespace UE::HLSL
{
#endif //__cplusplus

struct FDynamicWindSkeletonData
{
	/** The index of the first element of the FDynamicWindBoneData for this skeleton */
	uint BoneDataOffset;

	/** The height (in units) of the skeleton */
	float SkeletonHeight;

	/** How much to attenuate trunk bones in the skeleton (0-1) */
	float GustAttenuation;

	/** Packed: MaxSimulationGroupIndex (bits 0-30), bIsGroundCover (bit 31) */
	uint PackedSimGroupAndGroundCover;

	/** Byte offset of this skeleton's leaf-bone-path OffsetTable in LeafBonePathBuffer */
	uint LeafBonePathBufferOffset;

	/** Total number of leaf bones in this skeleton */
	uint NumLeafBones;

	/** Total number of bones in this skeleton (used by IntegrateCS for early-out). */
	uint NumBones;

	/** Base index into the bone state buffer for this asset's cardinal sim slots.
	 *  Layout: 8 directionality slices × NumBones states each.
	 *  Newly-activated tracks seed their state from CardinalStateBase + DirectionalityIndex × NumBones. */
	uint CardinalStateBase;
};

struct FDynamicWindBoneData
{
	uint2  PackedBindPoseRotation;     // 8B: half4 quat (x,y,z,w)
	float3 BindPosePosition;           // 12B: cm, full precision (large skeletons need it)
	uint   PackedParentAndFlags;       // 4B: ParentIdx(16) | IsTrunk(1) | SimGroup(7) | MaxSheddingHzQ(8)

	float  Stiffness;                  // 4B: N·m/rad, wide dynamic range
	float  Damping;                    // 4B: N·m·s/rad
	float  InvInertia;                 // 4B: 1/(kg·m²)
	float  DragArea;                   // 4B: m², wide dynamic range across bone classes

	uint   PackedAuthored1;            // 4B: half2 (Influence, DragCoeff)
	uint   PackedAuthored2;            // 4B: half2 (MaxBendAngle, SheddingCoefficient)
	uint   PackedAuthored3;            // 4B: half2 (BoneChainLength, SheddingFrequencyScale)

	uint2  PackedCenterOfPressureOffset; // 8B: half3 + 16-bit pad
	uint   _Pad;                         // 4B: align struct to 64B
};

struct FDynamicWindForce
{
	float3 Origin;
	float  Strength;     // dynamic pressure (Pa) at the source
	float  Radius;       // sphere of influence (cm)
	float  FalloffPower; // pow(saturate(1 - dist/radius), FalloffPower)
	float  _Pad0;
	float  _Pad1;
};

struct FDynamicWindPushCapsule
{
	float3 A;
	float  Radius;
	float3 B;
	float  Strength;
	float  PenetrationFalloff;
	float  _Pad0;
	float  _Pad1;
	float  _Pad2;
};

// Per-bone simulation state, split into two buffers to remove read-modify-write thrash:
//
//   FDynamicWindBendState  (16B): integrator output. Read+written by IntegrateCS; read-only in FK.
//                                  Half precision — small dynamic range, settled values, OK to round.
//
//   FDynamicWindWorldState (32B): FK output. Written by ConcatenateScatterCS, read-only in IntegrateCS
//                                  (self + parent reads for force lever arms and apparent-wind drag).
//                                  Mixed precision: float3 delta + float3 velocity (full precision
//                                  for motion-vector quality and apparent-wind drag), half4 quat.
struct FDynamicWindBendState
{
	uint2 PackedBendDir;        // half3 in 2 uints, 8B
	uint2 PackedBendVel;        // half3 in 2 uints, 8B
};

struct FDynamicWindWorldState
{
	uint2  PackedPrevGlobalRot;  // half4 in 2 uints, 8B
	float3 BoneVelocity;         // 12B, m/s. Full precision so apparent-wind drag at high
	                             // wind speeds doesn't quantize against the wind term.
	float3 PrevGlobalDelta;      // 12B, cm. Full precision for motion vector quality.
};

// Transient per-frame entry produced by IntegrateCS, consumed by ConcatenateScatterCS.
// Bundles the integrator's two outputs so FK reads both with a single load and avoids
// touching WorldState read-side (FK becomes pure write to WorldState).
struct FDynamicWindIntegrateOutput
{
	float4 LocalRotation;     // 16B: composed cardinal + bend rotation
	float3 PrevGlobalDelta;   // 12B: passed through from this frame's WorldState SRV read
	uint   _Pad;              // 4B → 32B
};

// One per (DataInstance, active slot). Slot index within a DataInstance: 0..7 cardinal,
// 8.. FK tracks. The dispatch grid is (slot, bone-chunk) so the shader derives the bone
// from GroupID.y * BONES_PER_GROUP + GroupThreadIndex.
struct FDynamicWindLeafTrackHeader
{
	uint SkeletonDataIndex;

	/** Byte offset of the current half of this slot's transform allocation. */
	uint CurrentTransformOffset;

	/** Byte offset of the previous half of this slot's transform allocation. */
	uint PreviousTransformOffset;

	uint DirectionalityIndex;        // 0..7 cardinal slice (cardinal slots), or snap-to-cardinal yaw bucket (FK tracks).

	/** Absolute base into BendStateBuffer / WorldStateBuffer for this slot's per-bone state. */
	uint BoneStateBaseIndex;

	/** Absolute base into LocalRotationBuffer for this slot's per-bone rotations. */
	uint LocalRotationBaseIndex;

	/** Total bones in the slot's transform allocation (for previous-half stride). */
	uint TotalTransformCount;

	/** Packed flags: bIsCardinal (bit 0), bIsNewlyActivated (bit 1), bWritePrevious (bit 2). */
	uint PackedFlags;
};

// One node along a leaf-bone path. Carries both the skeleton bone index (used for
// bone data lookup and parent chain walk) and the unified bone index (used as the
// transform-buffer write slot when this node is the bone owner).
struct FDynamicWindLeafPathNode
{
	uint SkeletonBoneIndex : 15;
	uint UnifiedBoneIndex  : 15;
	uint bIsLeaf           : 1;
	uint bIsOwned          : 1;
};

// Header for a leaf path. Followed by PathDepth FDynamicWindLeafPathNodes.
struct FDynamicWindLeafPathHeader
{
	uint PathDepth            : 16;
	uint RootUnifiedBoneIndex : 15;
	uint bIsRootOwned         : 1;
};

// One per (DataInstance, active slot). Slot index within a DataInstance: 0..7 cardinal,
// 8.. FK tracks. The dispatch grid is (slot, bone-chunk); bone index derived inside shader.
struct FDynamicWindIntegrateTrackHeader
{
	uint SkeletonDataIndex;
	uint BoneStateBaseIndex;
	uint LocalRotationBaseIndex;
	uint DirectionalityIndex;        // 0..7 cardinal slice (cardinal slots), or snap-to-cardinal yaw bucket (FK tracks).

	/** Packed: ForceOffset (bits 0-15), ForceCount (bits 16-31). */
	uint PackedForceRange;

	/** Packed: PushCapsuleOffset (bits 0-15), PushCapsuleCount (bits 16-31). */
	uint PackedPushCapsuleRange;

	/** Packed flags: bIsCardinal (bit 0), bIsNewlyActivated (bit 1). */
	uint PackedFlags;

	uint _Padding;  // Pad to 32 bytes for structured buffer alignment.
};

#ifdef __cplusplus
} // namespace UE::HLSL

using FDynamicWindSkeletonData         = UE::HLSL::FDynamicWindSkeletonData;
using FDynamicWindBoneData             = UE::HLSL::FDynamicWindBoneData;
using FDynamicWindLeafTrackHeader      = UE::HLSL::FDynamicWindLeafTrackHeader;
using FDynamicWindLeafPathNode         = UE::HLSL::FDynamicWindLeafPathNode;
using FDynamicWindForce                = UE::HLSL::FDynamicWindForce;
using FDynamicWindPushCapsule          = UE::HLSL::FDynamicWindPushCapsule;
using FDynamicWindBendState            = UE::HLSL::FDynamicWindBendState;
using FDynamicWindWorldState           = UE::HLSL::FDynamicWindWorldState;
using FDynamicWindIntegrateOutput      = UE::HLSL::FDynamicWindIntegrateOutput;
using FDynamicWindLeafPathHeader       = UE::HLSL::FDynamicWindLeafPathHeader;
using FDynamicWindIntegrateTrackHeader = UE::HLSL::FDynamicWindIntegrateTrackHeader;

// C++ setters for packed fields

inline void SetMaxSimulationGroupIndex(FDynamicWindSkeletonData& S, uint32 V) { S.PackedSimGroupAndGroundCover = (S.PackedSimGroupAndGroundCover & 0x80000000u) | (V & 0x7FFFFFFFu); }
inline void SetIsGroundCover(FDynamicWindSkeletonData& S, uint32 V) { S.PackedSimGroupAndGroundCover = (S.PackedSimGroupAndGroundCover & 0x7FFFFFFFu) | (V << 31); }


inline void SetTotalTransformCount(FDynamicWindLeafTrackHeader& H, uint32 V)    { H.TotalTransformCount = V; }
inline void SetLeafIsCardinal(FDynamicWindLeafTrackHeader& H, uint32 V)         { H.PackedFlags = (H.PackedFlags & ~1u)        | (V & 1u); }
inline void SetLeafIsNewlyActivated(FDynamicWindLeafTrackHeader& H, uint32 V)   { H.PackedFlags = (H.PackedFlags & ~(1u << 1)) | ((V & 1u) << 1); }
inline void SetLeafWritePrevious(FDynamicWindLeafTrackHeader& H, uint32 V)      { H.PackedFlags = (H.PackedFlags & ~(1u << 2)) | ((V & 1u) << 2); }

inline void SetIntegrateForceOffset(FDynamicWindIntegrateTrackHeader& H, uint32 V)       { H.PackedForceRange       = (H.PackedForceRange       & 0xFFFF0000u) | (V & 0xFFFFu); }
inline void SetIntegrateForceCount(FDynamicWindIntegrateTrackHeader& H, uint32 V)        { H.PackedForceRange       = (H.PackedForceRange       & 0x0000FFFFu) | ((V & 0xFFFFu) << 16); }
inline void SetIntegratePushCapsuleOffset(FDynamicWindIntegrateTrackHeader& H, uint32 V) { H.PackedPushCapsuleRange = (H.PackedPushCapsuleRange & 0xFFFF0000u) | (V & 0xFFFFu); }
inline void SetIntegratePushCapsuleCount(FDynamicWindIntegrateTrackHeader& H, uint32 V)  { H.PackedPushCapsuleRange = (H.PackedPushCapsuleRange & 0x0000FFFFu) | ((V & 0xFFFFu) << 16); }
inline void SetIntegrateIsCardinal(FDynamicWindIntegrateTrackHeader& H, uint32 V)        { H.PackedFlags            = (H.PackedFlags            & ~1u)        | (V & 1u); }
inline void SetIntegrateIsNewlyActivated(FDynamicWindIntegrateTrackHeader& H, uint32 V)  { H.PackedFlags            = (H.PackedFlags            & ~2u)        | ((V & 1u) << 1); }

// Packed layout: ParentIndex (16) | bIsTrunkBone (1) | SimulationGroupIndex (7). Bits 24-31 unused.
inline void SetBoneParentIndex(FDynamicWindBoneData& B, uint32 V) { B.PackedParentAndFlags = (B.PackedParentAndFlags & ~0xFFFFu) | (V & 0xFFFFu); }
inline void SetBoneIsTrunkBone(FDynamicWindBoneData& B, uint32 V) { B.PackedParentAndFlags = (B.PackedParentAndFlags & ~(1u << 16)) | ((V & 1u) << 16); }
inline void SetBoneSimulationGroupIndex(FDynamicWindBoneData& B, uint32 V) { B.PackedParentAndFlags = (B.PackedParentAndFlags & ~(0x7Fu << 17)) | ((V & 0x7Fu) << 17); }

// Signed overload: maps INDEX_NONE to the unset sentinel (0x7F) and clamps positive
// values to 0x7E (the largest representable group index in the 7-bit field).
inline void SetBoneSimulationGroupIndex(FDynamicWindBoneData& B, int32 SignedIndex)
{
	constexpr uint32 UnsetSentinel = 0x7Fu;
	constexpr int32  MaxValue      = 0x7E;
	const uint32 Packed = (SignedIndex == INDEX_NONE) ? UnsetSentinel : uint32(FMath::Clamp(SignedIndex, 0, MaxValue));
	SetBoneSimulationGroupIndex(B, Packed);
}

// Pack a (low, high) pair of floats into a uint as half-precision.
inline uint32 PackHalf2_CPU(float Low, float High)
{
	return FFloat16(Low).Encoded | (uint32(FFloat16(High).Encoded) << 16);
}

inline void SetBoneInfluence(FDynamicWindBoneData& B, float Influence) { B.PackedAuthored1 = (B.PackedAuthored1 & 0xFFFF0000u) | FFloat16(Influence).Encoded; }
inline void SetBoneDragCoeff(FDynamicWindBoneData& B, float DragCoeff) { B.PackedAuthored1 = (B.PackedAuthored1 & 0x0000FFFFu) | (uint32(FFloat16(DragCoeff).Encoded) << 16); }
inline void SetBoneMaxBendAngle(FDynamicWindBoneData& B, float MaxBendAngle) { B.PackedAuthored2 = (B.PackedAuthored2 & 0xFFFF0000u) | FFloat16(MaxBendAngle).Encoded; }
inline void SetBoneSheddingCoefficient(FDynamicWindBoneData& B, float Shedding) { B.PackedAuthored2 = (B.PackedAuthored2 & 0x0000FFFFu) | (uint32(FFloat16(Shedding).Encoded) << 16); }
inline void SetBoneChainLength(FDynamicWindBoneData& B, float ChainLength) { B.PackedAuthored3 = (B.PackedAuthored3 & 0xFFFF0000u) | FFloat16(ChainLength).Encoded; }
inline void SetBoneSheddingFrequencyScale(FDynamicWindBoneData& B, float Scale) { B.PackedAuthored3 = (B.PackedAuthored3 & 0x0000FFFFu) | (uint32(FFloat16(Scale).Encoded) << 16); }

inline void SetBoneBindPoseRotation(FDynamicWindBoneData& B, FVector4f Q)
{
	// Canonicalize to w >= 0 so half precision unpacks unambiguously.
	if (Q.W < 0.0f) { Q = -Q; }
	B.PackedBindPoseRotation.X = PackHalf2_CPU(Q.X, Q.Y);
	B.PackedBindPoseRotation.Y = PackHalf2_CPU(Q.Z, Q.W);
}

inline void SetBoneCenterOfPressureOffset(FDynamicWindBoneData& B, FVector3f V)
{
	B.PackedCenterOfPressureOffset.X = PackHalf2_CPU(V.X, V.Y);
	B.PackedCenterOfPressureOffset.Y = PackHalf2_CPU(V.Z, 0.0f);
}

#else // HLSL accessors for packed fields

uint GetMaxSimulationGroupIndex(FDynamicWindSkeletonData S) { return S.PackedSimGroupAndGroundCover & 0x7FFFFFFFu; }
uint GetIsGroundCover(FDynamicWindSkeletonData S) { return S.PackedSimGroupAndGroundCover >> 31; }


uint GetTotalTransformCount(FDynamicWindLeafTrackHeader H) { return H.TotalTransformCount; }
uint GetLeafIsCardinal(FDynamicWindLeafTrackHeader H)       { return  H.PackedFlags        & 1u; }
uint GetLeafIsNewlyActivated(FDynamicWindLeafTrackHeader H) { return (H.PackedFlags >> 1) & 1u; }
uint GetLeafWritePrevious(FDynamicWindLeafTrackHeader H)    { return (H.PackedFlags >> 2) & 1u; }

uint GetIntegrateForceOffset(FDynamicWindIntegrateTrackHeader H)       { return  H.PackedForceRange       & 0xFFFFu; }
uint GetIntegrateForceCount(FDynamicWindIntegrateTrackHeader H)        { return  H.PackedForceRange       >> 16; }
uint GetIntegratePushCapsuleOffset(FDynamicWindIntegrateTrackHeader H) { return  H.PackedPushCapsuleRange & 0xFFFFu; }
uint GetIntegratePushCapsuleCount(FDynamicWindIntegrateTrackHeader H)  { return  H.PackedPushCapsuleRange >> 16; }
uint GetIntegrateIsCardinal(FDynamicWindIntegrateTrackHeader H)        { return  H.PackedFlags            & 1u; }
uint GetIntegrateIsNewlyActivated(FDynamicWindIntegrateTrackHeader H)  { return (H.PackedFlags >> 1)      & 1u; }

uint GetBoneParentIndex(FDynamicWindBoneData B) { return B.PackedParentAndFlags & 0xFFFFu; }
uint GetBoneIsTrunkBone(FDynamicWindBoneData B) { return (B.PackedParentAndFlags >> 16) & 1u; }
uint GetBoneSimulationGroupIndex(FDynamicWindBoneData B) { return (B.PackedParentAndFlags >> 17) & 0x7Fu; }

// FDynamicWindBoneData accessors. The struct keeps frequently-accessed authored values
// in half-precision packed pairs to fit 64B for cache alignment; these inline accessors
// hide the unpack ops at call sites.
float4 GetBoneBindPoseRotation(FDynamicWindBoneData B)
{
	const float4 Q = float4(
		f16tof32(B.PackedBindPoseRotation.x & 0xFFFFu),
		f16tof32(B.PackedBindPoseRotation.x >> 16),
		f16tof32(B.PackedBindPoseRotation.y & 0xFFFFu),
		f16tof32(B.PackedBindPoseRotation.y >> 16));
	const float LenSq = dot(Q, Q);
	return (LenSq > 1e-8f) ? Q * rsqrt(LenSq) : float4(0, 0, 0, 1);
}

float3 GetBoneCenterOfPressureOffset(FDynamicWindBoneData B)
{
	return float3(
		f16tof32(B.PackedCenterOfPressureOffset.x & 0xFFFFu),
		f16tof32(B.PackedCenterOfPressureOffset.x >> 16),
		f16tof32(B.PackedCenterOfPressureOffset.y & 0xFFFFu));
}

float GetBoneInfluence(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored1 & 0xFFFFu); }
float GetBoneDragCoeff(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored1 >> 16); }
float GetBoneMaxBendAngle(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored2 & 0xFFFFu); }
float GetBoneSheddingCoefficient(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored2 >> 16); }
float GetBoneChainLength(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored3 & 0xFFFFu); }
float GetBoneSheddingFrequencyScale(FDynamicWindBoneData B) { return f16tof32(B.PackedAuthored3 >> 16); }

// State buffer pack/unpack helpers ===========================================================

uint2 PackHalf3(float3 V)
{
	return uint2(f32tof16(V.x) | (f32tof16(V.y) << 16), f32tof16(V.z));
}

float3 UnpackHalf3(uint2 Packed)
{
	return float3(f16tof32(Packed.x & 0xFFFFu), f16tof32(Packed.x >> 16), f16tof32(Packed.y & 0xFFFFu));
}

uint2 PackUnitQuat(float4 Q)
{
	// Canonicalize w >= 0 for stable half-precision round-trip. Q and -Q represent
	// the same rotation; choose the one with non-negative w.
	if (Q.w < 0.0f) Q = -Q;
	return uint2(f32tof16(Q.x) | (f32tof16(Q.y) << 16), f32tof16(Q.z) | (f32tof16(Q.w) << 16));
}

float4 UnpackUnitQuat(uint2 Packed)
{
	const float4 Q = float4(
		f16tof32(Packed.x & 0xFFFFu),
		f16tof32(Packed.x >> 16),
		f16tof32(Packed.y & 0xFFFFu),
		f16tof32(Packed.y >> 16));
	const float LenSq = dot(Q, Q);
	return (LenSq > 1e-8f) ? Q * rsqrt(LenSq) : float4(0, 0, 0, 1);
}

#endif //__cplusplus
