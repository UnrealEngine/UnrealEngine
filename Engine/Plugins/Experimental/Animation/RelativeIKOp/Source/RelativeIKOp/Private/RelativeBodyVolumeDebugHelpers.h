// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "RelativeBodyVolumeShape.h"
#include "UObject/NameTypes.h"

class FPrimitiveDrawInterface;

#if WITH_EDITOR

// Debug physics/volume body info for one node (source or target side)
struct FDebugDrawBodyInfo
{
	// Body bone name
	FName BodyName;
	// Scale factor
	FVector Scale;
	// Bone transform to apply
	FTransform BoneTfm;
	// TODO: Remove this once we base everything on volumes from init
	// For retargeting back from target to source 
	FTransform RetargetTfm = FTransform::Identity;
	// Volume data to render
	TArray<FRelativeBodyVolumeShape> Shapes;
	// If this is an FK volume (not an effector)
	bool bIsTrackingVolume = true;
};

// Retarget transform form target volume to source (since no source available for baked data)
void RetargetVolumeTargetSourceTfm(
	FTransform& OutRetargetTfm,
	FVector& OutRetargetScale,
	FTransform SourceTfm, FTransform TargetTfm);

// Draw all bodies from list of FDebugDrawBodyInfo
void DebugDrawBodies(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugDrawBodyInfo>& Bodies,
	bool bBakedData);

// Draw one body's volume shape, resolving its local shape-offset frame relative to a parent (bone) transform
void DrawDebugVolumeBody(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& ParentTransform,
	const FVector& Scale,
	const FRelativeBodyVolumeShape& Shape,
	const FLinearColor& Color);

// Shape-generic volume wireframe draw
void DrawOrientedVolume(
	FPrimitiveDrawInterface* InPDI,
	const FVector& BodyScale,
	const FTransform& BodyFrame,
	const FRelativeBodyVolumeShape& Shape,
	const FLinearColor& InColor,
	uint8 InDepthPriority,
	float InThickness);

#endif // WITH_EDITOR
