// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/BitArray.h"

#include "Templates/SharedPointer.h"

#include "UObject/SoftObjectPath.h"

class FArchiveCrc32;
struct FManagedArrayCollection;

namespace UE::Geometry { class FDynamicMesh3; }
namespace PV::Facades { class FFoliageFacade; }

/**
 * A single level of detail of a plant: the skeleton it was built from, the mesh, and its material slots.
 *
 * A copy shares Skeleton and Mesh with the source. GetMutableSkeletonCollection() and GetMutableMesh() copy
 * only the member they return, and DeepCopy() copies both. Each can swap its member out, so take any
 * reference or facade again after calling one.
 *
 * No member may hold a raw or hard UObject reference. Use a soft path, or UPVData::AddManagedResource().
 */
struct PROCEDURALVEGETATION_API FPVLODData
{
	TSharedPtr<FManagedArrayCollection> Skeleton;

	TSharedPtr<UE::Geometry::FDynamicMesh3> Mesh;

	/** One bit per skeleton point, set when the mesh was built from that point. Empty until the LOD is meshed. */
	TBitArray<> MeshedPoints;

	TArray<FSoftObjectPath> MaterialPaths;

	bool IsValid() const;

	/** @return True when MeshedPoints holds one bit per skeleton point. */
	bool HasMeshedPointsMask() const;

	FPVLODData DeepCopy() const;

	bool IsSkeletonShared() const;
	bool IsMeshShared() const;
	void UnshareSkeleton();
	void UnshareMesh();

	int32 AddUniqueMaterial(const FSoftObjectPath& InMaterial);

	void AddToCrc(FArchiveCrc32& Ar) const;

	PV::Facades::FFoliageFacade MakeFoliageFacade();
	PV::Facades::FFoliageFacade MakeFoliageFacade() const;

	const FManagedArrayCollection& GetSkeletonCollection() const;
	/** @return The skeleton for writing. Call InvalidateMesh() if the points change. */
	FManagedArrayCollection& GetMutableSkeletonCollection();

	UE::Geometry::FDynamicMesh3& GetMutableMesh();

	/** Drops the mesh and the meshed point mask. Call after any skeleton edit that changes the points. */
	void InvalidateMesh();

	int32 NumFoliageInstances() const;

	bool HasFoliage() const;
};
