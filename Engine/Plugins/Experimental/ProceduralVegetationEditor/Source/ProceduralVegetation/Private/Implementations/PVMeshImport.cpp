// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Implementations/PVMeshImport.h"

#include "Implementations/PVImporter_StaticMesh.h"
#include "Helpers/PVImportHelpers.h"
#include "Helpers/PVMeshSkinning.h"
#include "Params/PVImportStaticMeshParams.h"
#include "Facades/PVAttributesNames.h"
#include "Facades/PVBoneFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Helpers/PVAttributesHelper.h"
#include "Utils/PVAttributes.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "ConversionUtils/SceneComponentToDynamicMesh.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/GeometryCollection.h"

namespace PV::MeshImport
{
	namespace
	{
		// FGeometryCollection stores vertex positions under the "Vertex" attribute of the Vertices group.
		const FName VertexPositionAttributeName(TEXT("Vertex"));
		// Per-material asset path, keyed by material index. Mirrors the attribute PVMeshBuilder writes so
		// the retained geometry renders (and exports) with the source mesh's materials.
		const FName MaterialPathAttributeName(TEXT("MaterialPath"));

		// Returns the collection's own position array rather than a copy. Null if the geometry never landed.
		const TArray<FVector3f>* FindVertexPositions(const FManagedArrayCollection& InMeshCollection)
		{
			const TManagedArray<FVector3f>* VertexArray =
				InMeshCollection.FindAttributeTyped<FVector3f>(VertexPositionAttributeName, PV::GroupNames::VerticesGroup);
			return VertexArray ? &VertexArray->GetConstArray() : nullptr;
		}

		// Keeps the RETAINED geometry's material selection in step with the skeleton trace (FilterTrianglesUsingMaterials).
		// Returns false if no requested material resolves to a slot on the source mesh.
		bool FilterGeometryByMaterials(UE::Geometry::FDynamicMesh3& InOutDynamicMesh, const UStaticMesh* InStaticMesh, const TArray<FName>& InMaterialsToKeep)
		{
			TSet<int32> MaterialIDsToKeep;
			MaterialIDsToKeep.Reserve(InMaterialsToKeep.Num());
			for (const FName MaterialName : InMaterialsToKeep)
			{
				const int32 MaterialIndex = InStaticMesh->GetMaterialIndex(MaterialName);
				if (MaterialIndex != INDEX_NONE)
				{
					MaterialIDsToKeep.Add(MaterialIndex);
				}
			}

			if (MaterialIDsToKeep.Num() == 0)
			{
				return false;
			}

			UE::Geometry::FDynamicMeshAttributeSet* AttributeSet = InOutDynamicMesh.Attributes();
			const UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDAttribute = AttributeSet ? AttributeSet->GetMaterialID() : nullptr;
			if (!MaterialIDAttribute)
			{
				return false;
			}

			// Collect first, then remove, so we don't mutate topology while iterating.
			TArray<int32> TrianglesToRemove;
			for (const int32 TriangleID : InOutDynamicMesh.TriangleIndicesItr())
			{
				if (!MaterialIDsToKeep.Contains(MaterialIDAttribute->GetValue(TriangleID)))
				{
					TrianglesToRemove.Add(TriangleID);
				}
			}
			for (const int32 TriangleID : TrianglesToRemove)
			{
				InOutDynamicMesh.RemoveTriangle(TriangleID);
			}

			InOutDynamicMesh.RemoveUnusedVertices();
			InOutDynamicMesh.CompactInPlace();
			return true;
		}

		// The renderer indexes its material set by each face's MaterialID (a source material slot index), so publish one
		// index-aligned MaterialPath per slot - filtered-out slots go unreferenced. Without it the mesh renders untextured.
		void WriteMaterialPaths(const UStaticMesh* InStaticMesh, FManagedArrayCollection& OutMeshCollection)
		{
			const TArray<FStaticMaterial>& StaticMaterials = InStaticMesh->GetStaticMaterials();
			const int32 NumMaterials = FMath::Max(StaticMaterials.Num(), 1);

			if (!OutMeshCollection.HasGroup(FGeometryCollection::MaterialGroup))
			{
				OutMeshCollection.AddGroup(FGeometryCollection::MaterialGroup);
			}

			const int32 NumExistingMaterials = OutMeshCollection.NumElements(FGeometryCollection::MaterialGroup);
			if (NumExistingMaterials < NumMaterials)
			{
				OutMeshCollection.AddElements(NumMaterials - NumExistingMaterials, FGeometryCollection::MaterialGroup);
			}

			TManagedArray<FString>& MaterialPaths =
				*OutMeshCollection.FindOrAddAttributeTyped<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
			for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
			{
				const UMaterialInterface* Material = StaticMaterials.IsValidIndex(MaterialIndex)
					? ToRawPtr(StaticMaterials[MaterialIndex].MaterialInterface)
					: nullptr;
				MaterialPaths[MaterialIndex] = Material ? Material->GetPathName() : TEXT("None");
			}
		}

		// Schema parity with PVMeshBuilder's mesh output: consumers reading VerticesBranchIds/VerticesBranchPointIds
		// generically (e.g. PVExportHelper::GetVertexBoneWeights) would otherwise silently default to branch 0.
		void WriteVertexBranchIds(
			const FManagedArrayCollection& InSkeleton,
			const TMap<int32, int32>& InBudNumberToPointIndex,
			int32 InNumVertices,
			FManagedArrayCollection& OutMeshCollection)
		{
			PV::Facades::FBoneFacade::DefineSchema(OutMeshCollection);

			// Reverse-lookup: global skeleton Point index -> (BranchIndex, branch-local BranchPointIndex).
			TMap<int32, TPair<int32, int32>> PointIndexToBranchLocation;
			{
				const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(InSkeleton);
				const int32 NumBranches = BranchPoints.Num();
				for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
				{
					const TArray<int32>& PointIndices = BranchPoints[BranchIndex];
					for (int32 BranchPointIndex = 0; BranchPointIndex < PointIndices.Num(); ++BranchPointIndex)
					{
						PointIndexToBranchLocation.Add(PointIndices[BranchPointIndex], TPair<int32, int32>(BranchIndex, BranchPointIndex));
					}
				}
			}

			const PV::FBindBudNumbersAttributeConstView BudNumbers = PV::FBindBudNumbersAttribute::FindAttribute(OutMeshCollection);
			const PV::FBindWeightsAttributeConstView BindWeights = PV::FBindWeightsAttribute::FindAttribute(OutMeshCollection);

			PV::FVerticesBranchIdsAttributeView VertexBranchIds = PV::FVerticesBranchIdsAttribute::AddAttribute(OutMeshCollection);
			PV::FVerticesBranchPointIdsAttributeView VertexBranchPointIds = PV::FVerticesBranchPointIdsAttribute::AddAttribute(OutMeshCollection);

			for (int32 VertexIndex = 0; VertexIndex < InNumVertices; ++VertexIndex)
			{
				int32 BranchIndex = INDEX_NONE;
				int32 BranchPointIndex = INDEX_NONE;
				if (BudNumbers && BindWeights && BudNumbers.IsValidIndex(VertexIndex))
				{
					const TArray<int32>& VertexBudNumbers = BudNumbers[VertexIndex];
					const TArray<float>& VertexWeights = BindWeights[VertexIndex];

					float BestWeight = -1.0f;
					int32 BestBudNumber = INDEX_NONE;
					for (int32 InfluenceIndex = 0; InfluenceIndex < VertexBudNumbers.Num(); ++InfluenceIndex)
					{
						const float Weight = VertexWeights.IsValidIndex(InfluenceIndex) ? VertexWeights[InfluenceIndex] : 0.0f;
						if (Weight > BestWeight)
						{
							BestWeight = Weight;
							BestBudNumber = VertexBudNumbers[InfluenceIndex];
						}
					}
					if (const int32* PointIndex = InBudNumberToPointIndex.Find(BestBudNumber))
					{
						if (const TPair<int32, int32>* BranchLocation = PointIndexToBranchLocation.Find(*PointIndex))
						{
							BranchIndex = BranchLocation->Key;
							BranchPointIndex = BranchLocation->Value;
						}
					}
				}
				if (VertexBranchIds.IsValidIndex(VertexIndex))
				{
					VertexBranchIds[VertexIndex] = BranchIndex;
					VertexBranchPointIds[VertexIndex] = BranchPointIndex;
				}
			}
		}

		// The retained geometry / skin data of an imported-mesh package (everything that is NOT the plant skeleton).
		// Skipped when merging skeleton groups into a mesh collection so the geometry and binding stay intact.
		const TArray<FName> GeometryAndBindingGroups = {
			FGeometryCollection::VerticesGroup,
			FGeometryCollection::FacesGroup,
			FGeometryCollection::GeometryGroup,
			FGeometryCollection::TransformGroup,
			FGeometryCollection::MaterialGroup,
			PV::GroupNames::BonesGroup,
			PV::GroupNames::BindPoseGroup,
		};

		// The plant-skeleton groups (Points / Primitives / Details). Skipped when copying only the
		// geometry payload out of an imported-mesh package so a caller can substitute an edited skeleton.
		const TArray<FName> SkeletonGroups = {
			PV::GroupNames::PointGroup,
			PV::GroupNames::BranchGroup,
			PV::GroupNames::DetailsGroup,
		};

		// Feeds the checked accessors downstream Mesh consumers (notably the Foliage Distributor) use. Deliberately
		// omits the topology-mutating passes (ramps / noise / resample) so the BudNumber-keyed skin binding stays valid.
		void RecomputeMeshDataSkeletonAttributes(FManagedArrayCollection& OutMeshCollection)
		{
			PV::Facades::FBranchFacade BranchFacade(OutMeshCollection);
			if (BranchFacade.GetElementCount() == 0)
			{
				return;
			}
			BranchFacade.RecomputeBranchChildren();

			if (!PV::FPointNjordPixelIndexAttribute::HasAttribute(OutMeshCollection))
			{
				PV::FPointNjordPixelIndexAttribute::AddAttribute(OutMeshCollection);
			}

			PV::AttributesHelper::ComputeNjordPixelIndex(OutMeshCollection);
			PV::AttributesHelper::ComputeLengthFromRoot(OutMeshCollection);
			PV::AttributesHelper::ComputePointPlantGradient(OutMeshCollection);
			PV::AttributesHelper::ComputePointGroundGradient(OutMeshCollection);
			PV::AttributesHelper::ComputePointScaleGradient(OutMeshCollection);
			PV::AttributesHelper::ComputePointHullGradient(OutMeshCollection);
			PV::AttributesHelper::ComputePointMainTrunkGradient(OutMeshCollection);
		}
	}

	EImportResult ExtractSkeleton(
		const FPVImportStaticMeshParams& InParams,
		const FPVImportStaticMeshDebugParams& InDebugParams,
		FManagedArrayCollection& OutSkeletonCollection)
	{
		if (!InParams.StaticMeshAsset)
		{
			return EImportResult::InvalidSourceMesh;
		}
		if (InParams.StaticMeshAsset->IsCompiling())
		{
			return EImportResult::MeshNotReady;
		}

		// Reuses the existing static-mesh importer verbatim, so the Growth schema stays identical to Extract From Mesh.
		// Note it takes no LOD index - it always traces the default source model, which is what makes the result
		// shareable across every selected LOD.
		FPVImportStaticMeshOutput SkeletonOutput;
		const PV::StaticMeshImport::EImportResult SkeletonResult =
			PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(InParams, InDebugParams, SkeletonOutput);
		switch (SkeletonResult)
		{
		case PV::StaticMeshImport::EImportResult::Success:
			break;
		case PV::StaticMeshImport::EImportResult::MeshNotReady:
			return EImportResult::MeshNotReady;
		case PV::StaticMeshImport::EImportResult::InvalidMaterialFilter:
			return EImportResult::InvalidMaterialFilter;
		default:
			return EImportResult::FailedToGenerateGrowthData;
		}
		OutSkeletonCollection = MoveTemp(SkeletonOutput.GrowthDataCollection);

		return EImportResult::Success;
	}

	EImportResult ImportMeshAndBind(
		const FPVImportStaticMeshParams& InParams,
		const FManagedArrayCollection& InSkeleton,
		int32 InLODIndex,
		FManagedArrayCollection& OutMeshCollection)
	{
		if (!InParams.StaticMeshAsset)
		{
			return EImportResult::InvalidSourceMesh;
		}
		if (InParams.StaticMeshAsset->IsCompiling())
		{
			return EImportResult::MeshNotReady;
		}

		// Only the retained geometry follows InLODIndex; the bound skeleton comes in from the caller. bUseClosestLOD
		// tolerates a mesh with fewer source models than the requested index (it clamps rather than failing).
		{
			UE::Geometry::FDynamicMesh3 DynamicMesh;
			FText ErrorMessage;
			UE::Conversion::FStaticMeshConversionOptions Options;
			if (!UE::Conversion::StaticMeshToDynamicMesh(
					InParams.StaticMeshAsset, DynamicMesh, ErrorMessage, Options,
					UE::Conversion::EMeshLODType::SourceModel, InLODIndex, /*bUseClosestLOD=*/true))
			{
				return EImportResult::FailedToRetainGeometry;
			}

			if (!FilterGeometryByMaterials(DynamicMesh, InParams.StaticMeshAsset, InParams.MaterialsToKeep))
			{
				return EImportResult::InvalidMaterialFilter;
			}

			PV::ImportHelper::AddDynamicMeshToCollection(DynamicMesh, OutMeshCollection);
			WriteMaterialPaths(InParams.StaticMeshAsset, OutMeshCollection);
		}

		TArray<PV::MeshSkinning::FSkeletonFrame> SkeletonFrames;
		TMap<int32, int32> BudNumberToPointIndex;
		PV::MeshSkinning::ComputeSkeletonFrames(InSkeleton, SkeletonFrames, BudNumberToPointIndex);
		PV::MeshSkinning::WriteBindPose(SkeletonFrames, OutMeshCollection);

		// Aliased, not copied: the passes below only ADD attributes to OutMeshCollection, and adding an attribute
		// never resizes the Vertices group, so the position array can neither reallocate nor copy-on-write clone
		// underneath this reference. Taking a mutable handle to "Vertex" during binding would break that.
		const TArray<FVector3f>* VertexPositions = FindVertexPositions(OutMeshCollection);
		if (!VertexPositions)
		{
			return EImportResult::FailedToRetainGeometry;
		}
		PV::MeshSkinning::BindVertices(InSkeleton, SkeletonFrames, *VertexPositions, OutMeshCollection);

		WriteVertexBranchIds(InSkeleton, BudNumberToPointIndex, VertexPositions->Num(), OutMeshCollection);

		// Embeds the skeleton groups so the package is self-describing, but leaves it RAW - the derived-attribute
		// recompute is deferred to ConvertImportedMeshToMeshData. Skipped groups are the ones OutMeshCollection owns.
		InSkeleton.CopyTo(&OutMeshCollection, GeometryAndBindingGroups);

		return EImportResult::Success;
	}

	void ConvertImportedMeshToMeshData(
		const FManagedArrayCollection& InImportedMesh,
		FManagedArrayCollection& OutMeshData,
		const FManagedArrayCollection* InEditedSkeleton)
	{
		if (InEditedSkeleton)
		{
			// Mesh Builder deform path: skip the package's stale import-time skeleton groups and substitute the
			// edited skeleton, so the emitted skeleton matches the deformed geometry.
			InImportedMesh.CopyTo(&OutMeshData, SkeletonGroups);
			InEditedSkeleton->CopyTo(&OutMeshData, GeometryAndBindingGroups);
		}
		else
		{
			// Convert node: the package already carries its own import-time skeleton groups.
			InImportedMesh.CopyTo(&OutMeshData);
		}

		RecomputeMeshDataSkeletonAttributes(OutMeshData);
	}
}
