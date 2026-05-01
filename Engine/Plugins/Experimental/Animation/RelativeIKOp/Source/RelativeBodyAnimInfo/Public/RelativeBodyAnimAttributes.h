// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptMacros.h"

#include "RelativeBodyAnimAttributes.generated.h"

// Constraint type for pair constraints
// TODO: Probably need to store more info in order to capture non-floor constraints that aren't Full
UENUM(BlueprintType)
enum class ERelativeIKVertexConstraintType : uint8
{
	Full = 0,
	Normal = 1,
	InPlane = 2,
	Default = Full,
};

// Represents a single body or prop vertex at a single bone
// NOTE: Multiple edges can reference a vertex
USTRUCT(BlueprintType)
struct FRelativeIKVertInfo
{
	GENERATED_BODY()
	
	// Bone name associated with this vert
	UPROPERTY()
	FName BoneName = NAME_None;
	// Local body/prop transform
	UPROPERTY()
	FTransform LocalOffsetTfm = FTransform::Identity;
	// Is this a fixed (e.g. body bone)
	UPROPERTY()
	bool bIsFixed = false;
	// Don't retarget transform
	UPROPERTY()
	bool bAttachBone = false;
	// Allow scaling
	UPROPERTY()
	bool bAllowScale = false;
};

// Represents one vertex in body/prop constraint pair
USTRUCT(BlueprintType)
struct FRelativeIKVertEdgeInfo
{
	GENERATED_BODY()
	
	// Vertex info index
	UPROPERTY()
	int8 VertInfoIndex = INDEX_NONE;
};

USTRUCT(BlueprintType)
struct FRelativeIKPairInfo
{
	GENERATED_BODY()
	
	// NOTE: No vertedge references since we always organize edges/pair verts as VertEdgeIdx = 2*EdgeIdx + [0,1]
	
	// Does this edge contribute to pelvic motion op
	UPROPERTY()
	bool bContributeToPelvisMotion = false;
	// Constraint type of this pair, constraint type is always on the fixed vertex (currently 2*EdgeIdx + 1)
	// TODO: Can/should we allow interacting constraints (e.g. movable planar constraints, etc.)
	UPROPERTY()
	ERelativeIKVertexConstraintType ConstraintType = ERelativeIKVertexConstraintType::Full;
	// Plane normal for planar constraints (currently fixed) in local bone/body space
	UPROPERTY()
	FVector3f PlaneNormal = FVector3f::ZeroVector;
};

USTRUCT(BlueprintType)
struct FRelativeIKGraphInfo
{
	GENERATED_BODY()
	
	// Per vertex info (one per-goal/bone etc.)
	UPROPERTY()
	TArray<FRelativeIKVertInfo> Verts;
	// Per edge info, defines constraint pairs (EdgeIdx = VertEdgeIdx % 2)
	UPROPERTY()
	TArray<FRelativeIKPairInfo> Edges;
	// Per vert-edge info (2 per-edge, VertEdgeIdx = 2*EdgeIdx + [0 or 1])
	// TODO: Currently just ties back to vert info, can simplify to int if don't need more data
	UPROPERTY()
	TArray<FRelativeIKVertEdgeInfo> VertEdges;
};

USTRUCT(BlueprintType)
struct FRelativeIKFrameData
{
	GENERATED_BODY()
	
	// Matches VertEdges (2 per-edge, frame local ref points)
	UPROPERTY()
	TArray<FVector3f> LocalPairPts;
};
