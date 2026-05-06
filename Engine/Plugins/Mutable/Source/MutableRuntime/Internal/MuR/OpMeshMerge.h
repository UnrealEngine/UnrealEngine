// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/ManagedPointer.h"

#define UE_API MUTABLERUNTIME_API 

namespace UE::Mutable::Private
{
	class FMesh;
	class FSkeleton;

	/** Merge two meshes into one new mesh */
	void MeshMerge(FMesh* Result, const FMesh* pFirst, const FMesh* pSecond, bool bMergeSurfaces);

	/** Merge multiple meshes into one new mesh. Meshes will be removed from the array after conversion to free memory. */
	void MeshMerge(FMesh* Result, TArray<TManagedPtr<const FMesh>>& Meshes);

	/** Merge two skeletons, OutRemappedOtherBoneIndices containts the map from bone in Other to bone in Base */
	UE_API void MergeSkeletons(FSkeleton& Base, const FSkeleton& Other, TArray<int32>& OutRemappedOtherBoneIndices);

	/** Merge multiple skeletons into a single one. */
	UE_API void MergeSkeletons(FSkeleton& Result, TArray<const FSkeleton*> Skeletons);
}

#undef UE_API
