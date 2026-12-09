// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreTypes.h"
#include "MaterialDomain.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"
#include "DataTypes/PVLODData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVImportHelpers.h"
#include "Helpers/PVMeshSkinning.h"

#include "Implementations/PVMeshBuilder.h"

#include "Materials/Material.h"

#include "Misc/AssertionMacros.h"

#include "Templates/SharedPointer.h"

#include "Tests/PVMockTree.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

/** Mock-tree mesher fixture, for tests that need a meshed LOD chain or a mock imported chain. */
namespace PVTestFixtures
{
	// Fixed values, because tests assert against the geometry they produce.
	inline constexpr int32 SkeletonResolution = 4;
	inline constexpr int32 NoiseSeed = 1337;
	inline constexpr float NoiseStrength = 5.0f;
	inline constexpr float NoiseFrequency = 0.05f;

	// Radius of the mock tree's root point, and how much it tapers per point.
	inline constexpr float RootPointScale = 12.0f;
	inline constexpr float PointScaleTaper = 0.5f;

	inline TSharedRef<FManagedArrayCollection> MakeSkeleton()
	{
		const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

		const PV::FPointScaleAttributeView PointScale = PV::FPointScaleAttribute::FindAttribute(*Collection);


		check(PointScale.IsValid());

		for (int32 PointIndex = 0; PointIndex < PointScale.Num(); ++PointIndex)
		{
			PointScale[PointIndex] = RootPointScale - PointScaleTaper * PointIndex;
		}

		return Collection;
	}

	inline FPVMeshBuilderParams MakeParams()
	{
		FPVMeshBuilderParams Params;

		FPVSkeletonShapingEntry& Entry = Params.SkeletonShaping.Entries.AddDefaulted_GetRef();
		Entry.Generation = 1;
		Entry.bImpactRemainingGenerations = true;
		Entry.NoiseStrength = NoiseStrength;
		Entry.NoiseFrequency = NoiseFrequency;
		Entry.NoiseSeed = NoiseSeed;
		Entry.Smoothness = 0.0f;

		Params.MaterialDetails.MaterialSetups.AddDefaulted_GetRef().Material = UMaterial::GetDefaultMaterial(MD_Surface);

		return Params;
	}

	inline FPVMeshBuilderLODParams MakeLODParams(const float PointRemoval, const float SegmentReduction)
	{
		FPVMeshBuilderLODParams LODParams;
		LODParams.MeshDetails.PointRemoval = PointRemoval;
		LODParams.MeshDetails.SegmentReduction = SegmentReduction;

		return LODParams;
	}

	inline bool BuildBase(const FPVMeshBuilderParams& InParams, FManagedArrayCollection& OutBaseSkeleton)
	{
		const TSharedRef<FManagedArrayCollection> Skeleton = MakeSkeleton();
		const FManagedArrayCollection EmptyPlantProfile;
		return FPVMeshBuilder::BuildSharedBaseSkeleton(*Skeleton, EmptyPlantProfile, InParams, SkeletonResolution, OutBaseSkeleton);
	}

	inline bool GenerateChain(const FPVMeshBuilderParams& InParams, const TArray<FPVMeshBuilderLODParams>& InLODParams, TArray<FPVLODData>& OutLODs)
	{
		FManagedArrayCollection BaseSkeleton;
		if (!BuildBase(InParams, BaseSkeleton))
		{
			return false;
		}

		const FManagedArrayCollection EmptyPlantProfile;
		FPVMeshBuilder::GenerateMeshLODs(MoveTemp(BaseSkeleton), EmptyPlantProfile, InParams, InLODParams, OutLODs);

		return true;
	}

	// Fewest ring vertices that still form a shell.
	inline constexpr int32 MinImportedRingVertices = 3;

	// Distance from a skeleton point to the ring vertices around it.
	inline constexpr float ImportedRingRadius = 5.0f;

	inline void WriteVertexBranchIds(const TArray<PV::MeshSkinning::FSkeletonFrame>& InFrames,
		const TMap<int32, int32>& InBudNumberToPointIndex, FManagedArrayCollection& OutMeshData)
	{
		const PV::FBindBudNumbersAttributeConstView BindBudNumbers = PV::FBindBudNumbersAttribute::FindAttribute(OutMeshData);
		const PV::FBindWeightsAttributeConstView BindWeights = PV::FBindWeightsAttribute::FindAttribute(OutMeshData);
		if (!BindBudNumbers || !BindWeights)
		{
			return;
		}

		const PV::FVerticesBranchIdsAttributeView VertexBranchIds = PV::FVerticesBranchIdsAttribute::AddAttribute(OutMeshData, INDEX_NONE);
		const PV::FVerticesBranchPointIdsAttributeView VertexBranchPointIds =
			PV::FVerticesBranchPointIdsAttribute::AddAttribute(OutMeshData, INDEX_NONE);

		for (int32 VertexIndex = 0; VertexIndex < BindBudNumbers.Num(); ++VertexIndex)
		{
			const TArray<int32>& VertexBudNumbers = BindBudNumbers[VertexIndex];
			const TArray<float>& VertexWeights = BindWeights[VertexIndex];

			int32 DominantBud = INDEX_NONE;
			float BestWeight = -1.0f;
			for (int32 InfluenceIndex = 0; InfluenceIndex < VertexBudNumbers.Num(); ++InfluenceIndex)
			{
				const float Weight = VertexWeights.IsValidIndex(InfluenceIndex) ? VertexWeights[InfluenceIndex] : 0.0f;
				if (Weight > BestWeight)
				{
					BestWeight = Weight;
					DominantBud = VertexBudNumbers[InfluenceIndex];
				}
			}

			int32 BranchIndex = INDEX_NONE;
			int32 BranchPointIndex = INDEX_NONE;
			if (const int32* PointIndex = InBudNumberToPointIndex.Find(DominantBud))
			{
				if (InFrames.IsValidIndex(*PointIndex))
				{
					BranchIndex = InFrames[*PointIndex].BranchIndex;
					BranchPointIndex = InFrames[*PointIndex].BranchPointIndex;
				}
			}

			if (VertexBranchIds.IsValidIndex(VertexIndex) && VertexBranchPointIds.IsValidIndex(VertexIndex))
			{
				VertexBranchIds[VertexIndex] = BranchIndex;
				VertexBranchPointIds[VertexIndex] = BranchPointIndex;
			}
		}
	}

	inline void BindMeshToSkeleton(const FManagedArrayCollection& InSkeleton, const TArray<FVector3f>& InVertices, FManagedArrayCollection& OutMeshData)
	{
		TArray<PV::MeshSkinning::FSkeletonFrame> Frames;
		TMap<int32, int32> BudNumberToPointIndex;
		PV::MeshSkinning::ComputeSkeletonFrames(InSkeleton, Frames, BudNumberToPointIndex);
		PV::MeshSkinning::WriteBindPose(Frames, OutMeshData);
		PV::MeshSkinning::BindVertices(InSkeleton, Frames, InVertices, OutMeshData);
		WriteVertexBranchIds(Frames, BudNumberToPointIndex, OutMeshData);
	}

	inline void BuildBoundMeshData(const FManagedArrayCollection& InSkeleton, const TArray<FVector3f>& InVertices, FManagedArrayCollection& OutMeshData)
	{
		OutMeshData.AddElements(InVertices.Num(), PV::GroupNames::VerticesGroup);
		TManagedArray<FVector3f>& VertexArray =
			OutMeshData.AddAttribute<FVector3f>(FGeometryCollection::VertexPositionAttribute, PV::GroupNames::VerticesGroup);
		for (int32 VertexIndex = 0; VertexIndex < InVertices.Num(); ++VertexIndex)
		{
			VertexArray[VertexIndex] = InVertices[VertexIndex];
		}

		BindMeshToSkeleton(InSkeleton, InVertices, OutMeshData);
	}

	inline void BuildImportedTubeMesh(const FManagedArrayCollection& InSkeleton, const int32 InRingVertices, UE::Geometry::FDynamicMesh3& OutMesh)
	{
		using namespace UE::Geometry;

		OutMesh.EnableAttributes();
		OutMesh.Attributes()->EnableMaterialID();

		FDynamicMeshNormalOverlay* const Normals = OutMesh.Attributes()->PrimaryNormals();
		FDynamicMeshUVOverlay* const UVs = OutMesh.Attributes()->PrimaryUV();
		FDynamicMeshMaterialAttribute* const MaterialIDs = OutMesh.Attributes()->GetMaterialID();

		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(InSkeleton);
		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(InSkeleton);
		if (InRingVertices < MinImportedRingVertices || !Positions || !BranchPoints)
		{
			return;
		}

		TArray<int32> NormalElements;
		TArray<int32> UVElements;

		TArray<int32> PreviousRing;
		TArray<int32> CurrentRing;
		for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
		{
			PreviousRing.Reset();

			for (const int32 PointIndex : BranchPoints[BranchIndex])
			{
				if (!Positions.IsValidIndex(PointIndex))
				{
					continue;
				}

				CurrentRing.Reset();
				for (int32 RingIndex = 0; RingIndex < InRingVertices; ++RingIndex)
				{
					const float Angle = 2.0f * UE_PI * RingIndex / InRingVertices;
					const FVector3f Offset(ImportedRingRadius * FMath::Cos(Angle), ImportedRingRadius * FMath::Sin(Angle), 0.0f);

					CurrentRing.Add(OutMesh.AppendVertex(FVector(Positions[PointIndex] + Offset)));
					NormalElements.Add(Normals->AppendElement(Offset.GetSafeNormal()));
					UVElements.Add(UVs->AppendElement(FVector2f(RingIndex / static_cast<float>(InRingVertices), static_cast<float>(PointIndex))));
				}

				for (int32 RingIndex = 0; RingIndex < PreviousRing.Num(); ++RingIndex)
				{
					const int32 NextRingIndex = (RingIndex + 1) % InRingVertices;
					const FIndex3i Triangles[] = {
						FIndex3i(PreviousRing[RingIndex], CurrentRing[RingIndex], CurrentRing[NextRingIndex]),
						FIndex3i(PreviousRing[RingIndex], CurrentRing[NextRingIndex], PreviousRing[NextRingIndex])
					};

					for (const FIndex3i& Triangle : Triangles)
					{
						const int32 TriangleId = OutMesh.AppendTriangle(Triangle);
						if (TriangleId < 0)
						{
							continue;
						}

						Normals->SetTriangle(TriangleId, FIndex3i(NormalElements[Triangle.A], NormalElements[Triangle.B], NormalElements[Triangle.C]));
						UVs->SetTriangle(TriangleId, FIndex3i(UVElements[Triangle.A], UVElements[Triangle.B], UVElements[Triangle.C]));
						MaterialIDs->SetValue(TriangleId, 0);
					}
				}

				PreviousRing = CurrentRing;
			}
		}
	}

	inline FManagedArrayCollection MakeImportedMeshCollection(const FManagedArrayCollection& InSkeleton, const int32 InRingVertices)
	{
		UE::Geometry::FDynamicMesh3 TubeMesh;
		BuildImportedTubeMesh(InSkeleton, InRingVertices, TubeMesh);

		FManagedArrayCollection MeshCollection;
		PV::ImportHelper::AddDynamicMeshToCollection(TubeMesh, MeshCollection);

		const FName MaterialPathAttributeName(TEXT("MaterialPath"));
		if (!MeshCollection.HasGroup(FGeometryCollection::MaterialGroup))
		{
			MeshCollection.AddGroup(FGeometryCollection::MaterialGroup);
		}
		if (MeshCollection.NumElements(FGeometryCollection::MaterialGroup) == 0)
		{
			MeshCollection.AddElements(1, FGeometryCollection::MaterialGroup);
		}
		TManagedArray<FString>& MaterialPaths =
			*MeshCollection.FindOrAddAttributeTyped<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
		for (int32 MaterialIndex = 0; MaterialIndex < MaterialPaths.Num(); ++MaterialIndex)
		{
			MaterialPaths[MaterialIndex] = UMaterial::GetDefaultMaterial(MD_Surface)->GetPathName();
		}

		if (const TManagedArray<FVector3f>* const VertexPositions =
			MeshCollection.FindAttributeTyped<FVector3f>(FGeometryCollection::VertexPositionAttribute, PV::GroupNames::VerticesGroup))
		{
			BindMeshToSkeleton(InSkeleton, VertexPositions->GetConstArray(), MeshCollection);
		}

		return MeshCollection;
	}

	inline UPVImportedMeshLODData* MakeImportedMeshLODChain(const FManagedArrayCollection& InSkeleton, const TConstArrayView<int32> InRingVertexCounts)
	{
		UPVImportedMeshLODData* LODData = NewObject<UPVImportedMeshLODData>();

		FManagedArrayCollection SkeletonCopy(InSkeleton);
		LODData->Initialize(MoveTemp(SkeletonCopy));

		for (int32 EntryIndex = 0; EntryIndex < InRingVertexCounts.Num(); ++EntryIndex)
		{
			LODData->AddLODMesh(MakeImportedMeshCollection(InSkeleton, InRingVertexCounts[EntryIndex]), EntryIndex);
		}

		return LODData;
	}

	inline UPVImportedMeshLODData* MakeImportedMeshLODChain(const FManagedArrayCollection& InSkeleton, const int32 InNumEntries)
	{
		TArray<int32> RingVertexCounts;
		RingVertexCounts.Reserve(InNumEntries);
		for (int32 EntryIndex = 0; EntryIndex < InNumEntries; ++EntryIndex)
		{
			RingVertexCounts.Add(MinImportedRingVertices + InNumEntries - 1 - EntryIndex);
		}

		return MakeImportedMeshLODChain(InSkeleton, RingVertexCounts);
	}

	inline UPVImportedMeshData* MakeImportedMeshData(const FManagedArrayCollection& InSkeleton, const int32 InRingVertices = MinImportedRingVertices)
	{
		UPVImportedMeshData* MeshData = NewObject<UPVImportedMeshData>();

		FManagedArrayCollection SkeletonCopy(InSkeleton);
		MeshData->Initialize(MoveTemp(SkeletonCopy));
		MeshData->SetMesh(MakeImportedMeshCollection(InSkeleton, InRingVertices));

		return MeshData;
	}

	inline bool HasImportedProvenance(const FPVLODData& InLOD)
	{
		if (!InLOD.Mesh)
		{
			return false;
		}

		const PV::TDynamicMeshVertexAttributeDefinition<int32> PartTypeDefinition(PV::AttributeNames::MeshPartType);
		return PartTypeDefinition.GetAttribute(*InLOD.Mesh) != nullptr;
	}

	inline int32 CountMeshPartVertices(const FPVLODData& InLOD, const EPVMeshPartType InPartType)
	{
		if (!InLOD.Mesh)
		{
			return 0;
		}

		const PV::TDynamicMeshVertexAttributeDefinition<int32> PartTypeDefinition(PV::AttributeNames::MeshPartType);
		const PV::TDynamicMeshVertexAttributeExt<int32>* const PartTypes = PartTypeDefinition.GetAttribute(*InLOD.Mesh);
		if (!PartTypes)
		{
			return 0;
		}

		int32 NumMatching = 0;
		for (const int32 VertexId : InLOD.Mesh->VertexIndicesItr())
		{
			NumMatching += static_cast<EPVMeshPartType>(PartTypes->GetValue(VertexId)) == InPartType ? 1 : 0;
		}

		return NumMatching;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
