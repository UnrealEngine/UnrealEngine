// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/ManagedPointer.h"

#define UE_API MUTABLERUNTIME_API 

namespace UE::Mutable::Private
{
	class FMesh;
	class FSkeleton;

	struct FMeshMergeScratchMeshes
	{
		TManagedPtr<FMesh> FirstReformat;
		TManagedPtr<FMesh> SecondReformat;
	};

	/** Merge two meshes into one new mesh */
	void MeshMerge(FMesh* Result, const FMesh* pFirst, const FMesh* pSecond, bool bMergeSurfaces, FMeshMergeScratchMeshes& ScratchMeshes);

	/** Merge two skeletons, OutRemappedOtherBoneIndices containts the map from bone in Other to bone in Base */
	UE_API void MergeSkeletons(FSkeleton& Base, const FSkeleton& Other, TArray<int32>& OutRemappedOtherBoneIndices);
}

#undef UE_API
