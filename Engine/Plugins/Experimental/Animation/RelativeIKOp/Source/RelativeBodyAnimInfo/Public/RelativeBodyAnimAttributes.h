// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Animation/AttributeTraits.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptMacros.h"
#include "UObject/StructOpsTypeTraits.h"

#include "RelativeBodyAnimAttributes.generated.h"

#define UE_API RELATIVEBODYANIMINFO_API

class FArchive;

// Constraint type for pair constraints
// TODO: Probably need to store more info in order to capture non-floor constraints that aren't Full
UENUM(MinimalAPI)
enum class ERelativeBodyNodeConstraintType : uint8
{
	Full = 0,
	Normal = 1,
	InPlane = 2,
	Default = Full,
};

// Graph node, a single body or prop (vert per-edge/framedata) at a single bone
// NOTE: Multiple edges can reference a node
USTRUCT(MinimalAPI)
struct FRelativeBodyNodeData
{
	GENERATED_BODY()

	// Bone name associated with this node
	UPROPERTY()
	FName BoneName = NAME_None;
	// Local body/prop transform
	UPROPERTY()
	FTransform LocalOffsetTfm = FTransform::Identity;
	// Force this node fixed (even if it would otherwise be a valid target)
	UPROPERTY()
	uint8 bForceFixed : 1 = false;
	// Attach-bone for props
	UPROPERTY()
	uint8 bAttachBone : 1 = false;
	// Allow per-frame scale computation
	UPROPERTY()
	uint8 bAllowScale : 1 = false;
	// Exclude this attach (prop) node from damping (only turns damping off, non-attach nodes are never damped)
	UPROPERTY()
	uint8 bForceUndamped : 1 = false;
	// Force this node copy global position when doing retargeting
	UPROPERTY()
	uint8 bForceGlobal : 1 = false;

	// Compact serialization
	friend FArchive& operator<<(FArchive& Ar, FRelativeBodyNodeData& N);
};

// Represents one endpoint of an edge: the node this end of the edge attaches to.
// Two FRelativeIKEdgeNodeInfo entries per edge (EdgeNodeIdx = 2*EdgeIdx + [0,1])
USTRUCT(MinimalAPI)
struct FRelativeBodyEdgeNodeData
{
	GENERATED_BODY()

	// Node info index
	UPROPERTY()
	int8 NodeIndex = INDEX_NONE;
	
	// True for the body-side anchor that contributes to pelvic motion offset (e.g. pelvis in pelvis-prop edge)
	UPROPERTY()
	uint8 bPelvisOffsetAnchor : 1 = false;

	// Compact serialization
	friend FArchive& operator<<(FArchive& Ar, FRelativeBodyEdgeNodeData& N);
};

USTRUCT(MinimalAPI)
struct FRelativeBodyPairData
{
	GENERATED_BODY()

	// NOTE: No edge-node references since we always organize edges/pair endpoints as EdgeNodeIdx = 2*EdgeIdx + [0,1]
	
	// Constraint type of this pair, constraint type is always on the fixed node (currently 2*EdgeIdx + 1)
	// TODO: Can/should we allow interacting constraints (e.g. movable planar constraints, etc.)
	UPROPERTY()
	ERelativeBodyNodeConstraintType ConstraintType = ERelativeBodyNodeConstraintType::Full;
	// Plane normal for planar constraints (currently fixed) in local bone/body space
	UPROPERTY()
	FVector3f PlaneNormal = FVector3f::ZeroVector;
	
	// Whether to amplify this edge in future
	UPROPERTY()
    uint8 bNeverAmplify : 1 = false;

	// Compact serialization
	friend FArchive& operator<<(FArchive& Ar, FRelativeBodyPairData& P);
};

USTRUCT(MinimalAPI)
struct FRelativeBodyGraphData
{
	GENERATED_BODY()

	// TODO: Compute (crc32) hash on framedata during bake
	// A (semi-)unique ID for detecting anim change/reset
	UPROPERTY()
	uint32 UID = 0;

	// Per node info (one per-goal/bone etc.)
	UPROPERTY()
	TArray<FRelativeBodyNodeData> Nodes;
	// Per edge info, defines constraint pairs (EdgeIdx = EdgeNodeIdx / 2)
	UPROPERTY()
	TArray<FRelativeBodyPairData> Edges;
	// Per edge-node info (2 per-edge, EdgeNodeIdx = 2*EdgeIdx + [0 or 1])
	// TODO: Currently just ties back to node info, can simplify to int if don't need more data
	UPROPERTY()
	TArray<FRelativeBodyEdgeNodeData> EdgeNodes;

	// Compact serialization calls operator<< for subtype arrays (fallback to tagged)
	UE_API bool Serialize(FArchive& Ar);

	static UE_API const FName& GetAttributeName();
};

USTRUCT(MinimalAPI)
struct FRelativeBodyFrameData
{
	GENERATED_BODY()

	// Matches EdgeNodes (2 per-edge, frame local ref points)
	UPROPERTY()
	TArray<FVector3f> LocalPairPts;

	// Compact serialization (fallback to tagged)
	UE_API bool Serialize(FArchive& Ar);

	static UE_API const FName& GetAttributeName();
};

// Set up blend type traits for attribs
namespace UE::Anim
{
	// TODO: Evaluate perf improvement by setting blend/custom = false, and verify it stays in sync
	template<> struct TAttributeTypeTraits<FRelativeBodyGraphData> : TAttributeTypeTraitsBase<FRelativeBodyGraphData>
	{
		enum { IsBlendable = true, WithCustomBlendOperator = true, StepInterpolate = true };
	};
	template<> struct TAttributeTypeTraits<FRelativeBodyFrameData> : TAttributeTypeTraitsBase<FRelativeBodyFrameData>
	{
		enum { IsBlendable = true, WithCustomBlendOperator = true, StepInterpolate = false };
	};
}

// Custom serializer for GraphData/FrameData 
template<>
struct TStructOpsTypeTraits<FRelativeBodyGraphData> : public TStructOpsTypeTraitsBase2<FRelativeBodyGraphData>
{
	enum { WithSerializer = true };
};
template<>
struct TStructOpsTypeTraits<FRelativeBodyFrameData> : public TStructOpsTypeTraitsBase2<FRelativeBodyFrameData>
{
	enum { WithSerializer = true };
};

#undef UE_API
