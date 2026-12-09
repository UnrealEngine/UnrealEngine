// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVLODData.h"

#include "DynamicMesh/DynamicMesh3.h"

#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVAttributesHelper.h"

#include "Misc/StringBuilder.h"

#include "Serialization/ArchiveCrc32.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

bool FPVLODData::IsValid() const
{
	return Skeleton.IsValid() && Mesh.IsValid();
}

bool FPVLODData::HasMeshedPointsMask() const
{
	return Skeleton.IsValid() && MeshedPoints.Num() == Skeleton->NumElements(PV::GroupNames::PointGroup);
}

FPVLODData FPVLODData::DeepCopy() const
{
	FPVLODData Copy;

	if (Skeleton.IsValid())
	{
		Copy.Skeleton = MakeShared<FManagedArrayCollection>(*Skeleton);
	}

	if (Mesh.IsValid())
	{
		Copy.Mesh = MakeShared<UE::Geometry::FDynamicMesh3>(*Mesh);
	}

	Copy.MeshedPoints = MeshedPoints;
	Copy.MaterialPaths = MaterialPaths;

	return Copy;
}

bool FPVLODData::IsSkeletonShared() const
{
	return Skeleton.IsValid() && !Skeleton.IsUnique();
}

bool FPVLODData::IsMeshShared() const
{
	return Mesh.IsValid() && !Mesh.IsUnique();
}

void FPVLODData::UnshareSkeleton()
{
	if (IsSkeletonShared())
	{
		Skeleton = MakeShared<FManagedArrayCollection>(*Skeleton);
	}
}

void FPVLODData::UnshareMesh()
{
	if (IsMeshShared())
	{
		Mesh = MakeShared<UE::Geometry::FDynamicMesh3>(*Mesh);
	}
}

int32 FPVLODData::AddUniqueMaterial(const FSoftObjectPath& InMaterial)
{
	return MaterialPaths.AddUnique(InMaterial);
}

void FPVLODData::AddToCrc(FArchiveCrc32& Ar) const
{
	bool bHasSkeleton = Skeleton.IsValid();
	Ar << bHasSkeleton;
	if (bHasSkeleton)
	{
		PV::AttributesHelper::AddCollectionToCrc(*Skeleton, Ar);
	}

	bool bHasMesh = Mesh.IsValid();
	Ar << bHasMesh;
	if (bHasMesh)
	{
		PV::DynamicMeshAttributes::AddMeshToCrc(*Mesh, Ar);
	}

	Ar << const_cast<TBitArray<>&>(MeshedPoints);

	int32 NumMaterials = MaterialPaths.Num();
	Ar << NumMaterials;

	TStringBuilder<256> MaterialPathBuilder;
	for (const FSoftObjectPath& MaterialPath : MaterialPaths)
	{
		MaterialPathBuilder.Reset();
		MaterialPath.AppendString(MaterialPathBuilder);

		int32 PathLength = MaterialPathBuilder.Len();
		Ar << PathLength;
		Ar.Serialize(MaterialPathBuilder.GetData(), PathLength * static_cast<int64>(sizeof(TCHAR)));
	}
}

PV::Facades::FFoliageFacade FPVLODData::MakeFoliageFacade()
{
	return PV::Facades::FFoliageFacade(GetMutableSkeletonCollection());
}

PV::Facades::FFoliageFacade FPVLODData::MakeFoliageFacade() const
{
	return PV::Facades::FFoliageFacade(GetSkeletonCollection());
}

const FManagedArrayCollection& FPVLODData::GetSkeletonCollection() const
{
	check(Skeleton.IsValid());
	return *Skeleton;
}

FManagedArrayCollection& FPVLODData::GetMutableSkeletonCollection()
{
	check(Skeleton.IsValid());

	ensureMsgf(!Mesh.IsValid() || MeshedPoints.IsEmpty() || HasMeshedPointsMask(),
		TEXT("LOD skeleton carries %i points but its meshed point mask carries %i bits; the mesh describes a point set this skeleton no longer has."),
		Skeleton->NumElements(PV::GroupNames::PointGroup), MeshedPoints.Num());

	UnshareSkeleton();

	return *Skeleton;
}

UE::Geometry::FDynamicMesh3& FPVLODData::GetMutableMesh()
{
	check(Mesh.IsValid());

	UnshareMesh();

	return *Mesh;
}

void FPVLODData::InvalidateMesh()
{
	Mesh.Reset();
	MeshedPoints.Empty();
}

int32 FPVLODData::NumFoliageInstances() const
{
	if (!Skeleton.IsValid())
	{
		return 0;
	}

	const FManagedArrayCollection& SkeletonCollection = *Skeleton;
	return PV::FFoliageNameIDAttribute::FindAttribute(SkeletonCollection).Num();
}

bool FPVLODData::HasFoliage() const
{
	return NumFoliageInstances() > 0;
}
