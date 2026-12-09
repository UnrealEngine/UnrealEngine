// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "MeshDescription.h"
#include "StaticMeshOperations.h"
#include "HAL/ThreadSafeBool.h"

class UObject;

namespace UE::MetaHuman::TargetPreview
{
struct FDnaMeshSnapshot
{
	TArray<FVector> Positions;
	TArray<TArray<int32>> Faces;
	bool bReverseWinding = false;
};

/** Owned source data; worker tasks never access a UObject or an asset-owned reader. */
struct FBuildInput
{
	TUniquePtr<FMeshDescription> MeshDescription;
	TArray<int32> MaterialMap;
	TArray<FDnaMeshSnapshot> DnaMeshes;
	EComputeNTBsFlags NormalTangentFlags = EComputeNTBsFlags::None;
	FVector BuildScale = FVector::OneVector;
	bool bRemoveDegenerates = true;
};

struct FPreparedMesh
{
	Geometry::FDynamicMesh3 Mesh;
	TUniquePtr<Geometry::FDynamicMeshAABBTree3> Spatial;
};

struct FBuildResult
{
	TArray<TSharedPtr<const FPreparedMesh, ESPMode::ThreadSafe>> Meshes;
	FText Error;
};

/** Capture on the game thread, then build from the snapshot on a worker. */
bool Capture(UObject* InAsset, FBuildInput& OutInput, FText& OutError);
FBuildResult Build(FBuildInput&& InInput, const FThreadSafeBool& InCancelled);
}
