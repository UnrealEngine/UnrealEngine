// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionCollisionGeneration.h"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "IndexTypes.h"
#include "MeshPartitionEditorModule.h"
#include "Math/NumericLimits.h"
#include "MeshPartitionDependencyInterface.h"
#include "MeshAdapter/MeshVertexNormals.h"
#include "MeshSimplification.h"
#include "MeshConstraintsUtil.h"
#include "Operations/MeshClusterSimplifier.h"
#include "Operations/MeshIsoCurves.h"
#include "Operations/OffsetMeshToContainPoints.h"
#include "ProjectionTargets.h"
#include "VectorUtil.h"

#include "ProfilingDebugging/ScopedTimers.h"

namespace UE::MeshPartitionCollisionGenerationLocals
{
	using EAccuracyScaleCombine = UE::MeshPartition::Collision::EAccuracyScaleCombine;

	// Combine the enabled normal and weight scales, discarding disabled scales. Returns 1 if both disabled.
	double CombineAccuracyScales(double NormalScale, bool bNormalEnabled, double WeightScale, bool bWeightEnabled, EAccuracyScaleCombine CombineMode)
	{
		if (!bNormalEnabled)
		{
			return bWeightEnabled ? WeightScale : 1.;
		}
		if (!bWeightEnabled)
		{
			return NormalScale;
		}

		switch (CombineMode)
		{
		case EAccuracyScaleCombine::LeastAccurate:
			return FMath::Min(NormalScale, WeightScale);
		case EAccuracyScaleCombine::Multiply:
			return NormalScale * WeightScale;
		default:
			return FMath::Max(NormalScale, WeightScale);
		}
	}

	double CosDegrees(float AngleDeg)
	{
		return (double)FMath::Cos(FMath::DegreesToRadians(AngleDeg));
	}

	// Helper for scaling collision accuracy based on surface normal alignment
	struct FNormalAccuracyScale
	{
		bool bEnabled = false;
		double MaxScale = 1.;
		FVector3f AlignNormal = FVector3f::UnitZ();
		FVector2d AlignmentRange = FVector2d::Zero();

		FNormalAccuracyScale(const UE::MeshPartition::Collision::FCollisionSimplificationSettings& Settings)
			: bEnabled(Settings.bScaleAccuracyViaNormal)
		{
			if (bEnabled)
			{
				MaxScale = Settings.LocalAccuracyScale;
				AlignNormal = (FVector3f)Settings.ScaleAccuracyNormalDirection;
				if (!UE::Geometry::Normalize(AlignNormal))
				{
					AlignNormal = FVector3f::UnitZ();
				}
				AlignmentRange = FVector2d(CosDegrees(Settings.ScaleFromMaxNormalAngle), CosDegrees(Settings.ScaleToMinNormalAngle));
			}
		}

		double Get(const FVector3f& Normal) const
		{
			return FMath::GetMappedRangeValueClamped<double>(AlignmentRange, { 1., MaxScale }, Normal | AlignNormal);
		}

		// for a candidate edge, the better-aligned of its two ends decides
		double Get(const FVector3f& NormalA, const FVector3f& NormalB) const
		{
			return FMath::GetMappedRangeValueClamped<double>(AlignmentRange, { 1., MaxScale }, FMath::Max(NormalA | AlignNormal, NormalB | AlignNormal));
		}
	};

	// Helper for managing the different collision accuracy scale factors (normal, weight, below-Z-override)
	struct FAccuracyScales
	{
		FAccuracyScales(const UE::Geometry::FDynamicMesh3& EditMesh,
			const UE::MeshPartition::Collision::FCollisionSimplificationSettings& InSettings, const FTransform& InLocalToWorld)
			: Settings(InSettings)
			, LocalToWorld(InLocalToWorld)
			, NormalScale(InSettings)
		{
			using namespace UE::Geometry;

			if (Settings.HasDensityWeightEffect() && EditMesh.HasAttributes())
			{
				const FDynamicMeshAttributeSet* Attributes = EditMesh.Attributes();
				for (int32 Idx = 0; Idx < Attributes->NumWeightLayers(); ++Idx)
				{
					if (Attributes->GetWeightLayer(Idx)->GetName() == Settings.DensityWeightChannelName)
					{
						WeightLayer = Attributes->GetWeightLayer(Idx);
						break;
					}
				}
			}

			if (Settings.bOverrideErrorToleranceBelowWorldZ && Settings.ErrorTolerance > 0.f && Settings.ErrorToleranceBelowWorldZ > 0.f)
			{
				bOverrideBelowWorldZ = true;
				// scales measured error, so below Z the effective tolerance = ErrorTolerance / OverrideScale = ErrorToleranceBelowWorldZ
				OverrideScale = (double)Settings.ErrorTolerance / (double)Settings.ErrorToleranceBelowWorldZ;
			}
		}

		bool HasLocalScale() const
		{
			return NormalScale.bEnabled || WeightLayer != nullptr;
		}

		bool HasGeometricErrorScale() const
		{
			return HasLocalScale() || bOverrideBelowWorldZ;
		}

		// Scaling for the measured edge length
		double GetLocalScale(const UE::Geometry::FDynamicMesh3& Mesh, int32 VA, int32 VB) const
		{
			const bool bHasWeightScale = WeightLayer != nullptr;
			const double ScaleFromWeight = bHasWeightScale ? GetWeightScale(VA, VB) : 1.;
			const double ScaleFromNormal = NormalScale.bEnabled ? NormalScale.Get(Mesh.GetVertexNormal(VA), Mesh.GetVertexNormal(VB)) : 1.;
			return CombineAccuracyScales(ScaleFromNormal, NormalScale.bEnabled, ScaleFromWeight, bHasWeightScale, Settings.CombineWithNormalScale);
		}

		// Scaling for the measured geometric error; combines GetLocalScale and the below-Z override
		double GetGeometricErrorScale(const UE::Geometry::FDynamicMesh3& Mesh, int32 VA, int32 VB) const
		{
			if (bOverrideBelowWorldZ && IsEdgeBelowWorldZ(Mesh, VA, VB))
			{
				// Weights directly scale the override tolerance (ie treats it as a new baseline; does not use CombineWithNormalScale)
				return OverrideScale * (WeightLayer ? GetWeightScale(VA, VB) : 1.);
			}
			return GetLocalScale(Mesh, VA, VB);
		}

	private:
		double GetWeightScale(int32 VA, int32 VB) const
		{
			float WeightA = 0.f;
			float WeightB = 0.f;
			WeightLayer->GetValue(VA, &WeightA);
			WeightLayer->GetValue(VB, &WeightB);
			// favor the endpoint asking for more accuracy
			return FMath::Max(Settings.GetAccuracyScaleForWeight(WeightA), Settings.GetAccuracyScaleForWeight(WeightB));
		}

		bool IsEdgeBelowWorldZ(const UE::Geometry::FDynamicMesh3& Mesh, int32 VA, int32 VB) const
		{
			const double Threshold = (double)Settings.WorldZThreshold;
			return LocalToWorld.TransformPosition(Mesh.GetVertex(VA)).Z < Threshold
				&& LocalToWorld.TransformPosition(Mesh.GetVertex(VB)).Z < Threshold;
		}

		const UE::MeshPartition::Collision::FCollisionSimplificationSettings& Settings;
		FTransform LocalToWorld;
		FNormalAccuracyScale NormalScale;

		// null when the channel is off, inert, or its layer is not on the mesh
		const UE::Geometry::FDynamicMeshWeightAttribute* WeightLayer = nullptr;

		bool bOverrideBelowWorldZ = false;
		double OverrideScale = 1.;
	};

	// struct to organize additional QEM simplifier configuration that is not currently exposed to the user
	struct FQEMSimplifyMeshOptions
	{
		bool bAllowSeamCollapse = true;
		bool bAllowSeamSmoothing = true;
		bool bAllowSeamSplits = true;
		bool bPreserveVertexPositions = false;
		bool bRetainQuadricMemory = true;
		bool bAutoCompact = false;
	};

	template<typename SimplificationType>
	void SimplifyDynamicMesh(UE::Geometry::FDynamicMesh3& EditMesh, const UE::MeshPartition::Collision::FCollisionSimplificationSettings& SimplifySettings, const FTransform& LocalToWorld)
	{
		using namespace UE::Geometry;

		if (SimplifySettings.EdgeLength < 0 && SimplifySettings.ErrorTolerance < 0)
		{
			// no simplification requested
			return;
		}

		FQEMSimplifyMeshOptions QEMOptions;

		// UVs and normals are unused here
		if (EditMesh.HasAttributes())
		{
			EditMesh.Attributes()->SetNumUVLayers(0);
			EditMesh.Attributes()->SetNumNormalLayers(0);
		}

		// undo splitting done by uv layout
		FMergeCoincidentMeshEdges Welder(&EditMesh);
		Welder.Apply();

		// compute smooth vertex normals to guide error tolerances
		FMeshNormals::QuickComputeVertexNormals(EditMesh);
		
		// Standard simplifier setup
		SimplificationType Simplifier(&EditMesh);
		Simplifier.ProjectionMode = SimplificationType::ETargetProjectionMode::NoProjection;

		bool bUsingGeometricTolerance = SimplifySettings.ErrorTolerance >= 0;
		TUniquePtr<FDynamicMesh3> ProjectionMesh;
		TUniquePtr<FDynamicMeshAABBTree3> Spatial;
		FMeshProjectionTarget ProjectionTarget;
		if (bUsingGeometricTolerance)
		{
			ProjectionMesh = MakeUnique<FDynamicMesh3>(EditMesh);
			Spatial = MakeUnique<FDynamicMeshAABBTree3>(ProjectionMesh.Get(), true);
			ProjectionTarget.Mesh = ProjectionMesh.Get();
			ProjectionTarget.Spatial = Spatial.Get();
			Simplifier.SetProjectionTarget(&ProjectionTarget);
		}

		Simplifier.DEBUG_CHECK_LEVEL = 0;
		Simplifier.bRetainQuadricMemory = QEMOptions.bRetainQuadricMemory;
		Simplifier.bAllowSeamCollapse = QEMOptions.bAllowSeamCollapse;
		Simplifier.bLimitConstrainedSeamMovement = SimplifySettings.MaterialBoundaryDistanceTolerance > 0;
		if (QEMOptions.bAllowSeamCollapse)
		{
			Simplifier.SetEdgeFlipTolerance(1.e-5);
			if (EditMesh.HasAttributes())
			{
				EditMesh.Attributes()->SplitAllBowties();	// eliminate any bowties that might have formed on attribute seams.
			}
		}

		EEdgeRefineFlags MeshBoundaryConstraints = EEdgeRefineFlags::CollapseOnly;
		EEdgeRefineFlags GroupBorderConstraints = EEdgeRefineFlags::NoConstraint;
		EEdgeRefineFlags MaterialBorderConstraints = (EEdgeRefineFlags)((int)EEdgeRefineFlags::CollapseOnly | (int)EEdgeRefineFlags::NoTopologyMerge);

		FMeshConstraints Constraints;
		FMeshConstraintsUtil::ConstrainAllBoundariesAndSeams(Constraints, EditMesh,
			MeshBoundaryConstraints, GroupBorderConstraints, MaterialBorderConstraints,
			QEMOptions.bAllowSeamSplits, QEMOptions.bAllowSeamSmoothing, QEMOptions.bAllowSeamCollapse);
		constexpr double MeshBoundaryCornerAngleThresholdDegrees = 45.;
		FMeshConstraintsUtil::SetBoundaryConstraintsWithProjection(Constraints, FMeshConstraintsUtil::EBoundaryType::Mesh, EditMesh, MeshBoundaryCornerAngleThresholdDegrees);
		// Note: Corner angles are not very useful for material boundaries, as boundaries can be jagged from initial translation of vertex weights to triangle labels
		constexpr double MaterialBoundaryCornerAngleThresholdDegrees = 180.;
		FMeshConstraintsUtil::SetBoundaryConstraintsWithProjection(Constraints, FMeshConstraintsUtil::EBoundaryType::MaterialID, EditMesh, MaterialBoundaryCornerAngleThresholdDegrees, SimplifySettings.MaterialBoundaryDistanceTolerance);
		Simplifier.SetExternalConstraints(MoveTemp(Constraints));

		if (QEMOptions.bPreserveVertexPositions)
		{
			Simplifier.CollapseMode = SimplificationType::ESimplificationCollapseModes::MinimalExistingVertexError;
		}
		Simplifier.RegularizeWeight = .0000001;

		const FAccuracyScales AccuracyScales(EditMesh, SimplifySettings, LocalToWorld);

		if (bUsingGeometricTolerance)
		{
			Simplifier.GeometricErrorConstraint = SimplificationType::EGeometricErrorCriteria::PredictedPointToProjectionTarget;
			Simplifier.GeometricErrorTolerance = SimplifySettings.ErrorTolerance;
			if (AccuracyScales.HasGeometricErrorScale())
			{
				Simplifier.CustomGeometricErrorScaleF = [&AccuracyScales](const FDynamicMesh3& Mesh, int32 VA, int32 VB) -> double
				{
					return AccuracyScales.GetGeometricErrorScale(Mesh, VA, VB);
				};
			}
		}

		if (SimplifySettings.EdgeLength > 0)
		{
			if (AccuracyScales.HasLocalScale())
			{
				Simplifier.CustomEdgeLengthScaleF = [&AccuracyScales](const FDynamicMesh3& Mesh, int32 VA, int32 VB) -> double
				{
					return AccuracyScales.GetLocalScale(Mesh, VA, VB);
				};
			}
			Simplifier.SimplifyToEdgeLength(SimplifySettings.EdgeLength);
		}
		else
		{
			Simplifier.SimplifyToTriangleCount(1);
		}
	}

	// These checks reproduce tests in Chaos::CleanTrimesh
	bool ChaosIsDegenTri(const FVector3f& A, const FVector3f& B, const FVector3f& C)
	{
		if (A == B || A == C || B == C)
		{
			return true;
		}
		// anything that fails the first check should also fail this, but Chaos does both so doing the same here...
		const float SquaredArea = FVector3f::CrossProduct(A - B, A - C).SizeSquared();
		if (SquaredArea < UE_SMALL_NUMBER)
		{
			return true;
		}
		return false;
	}

	// Removes triangles that the physics system reports as degenerate geometry
	void RemoveDegenerateTriangles(FTriMeshCollisionData& CollisionData)
	{
		const bool bHasMaterials = !CollisionData.MaterialIndices.IsEmpty();
		int32 NumKept = 0;
		for (int32 Index = 0; Index < CollisionData.Indices.Num(); ++Index)
		{
			const FTriIndices Triangle = CollisionData.Indices[Index];
			if (ChaosIsDegenTri(CollisionData.Vertices[Triangle.v0], CollisionData.Vertices[Triangle.v1], CollisionData.Vertices[Triangle.v2]))
			{
				continue;
			}
			CollisionData.Indices[NumKept] = Triangle;
			if (bHasMaterials)
			{
				CollisionData.MaterialIndices[NumKept] = CollisionData.MaterialIndices[Index];
			}
			++NumKept;
		}
		CollisionData.Indices.SetNum(NumKept);
		if (bHasMaterials)
		{
			CollisionData.MaterialIndices.SetNum(NumKept);
		}
	}

	void DynamicMeshToCollisionMeshData(UE::Geometry::FDynamicMesh3& Mesh, FTriMeshCollisionData& CollisionData, bool bCopyMaterialIDs)
	{
		using namespace UE::Geometry;

		CollisionData.Vertices.Reset();
		CollisionData.Indices.Reset();
		CollisionData.MaterialIndices.Reset();

		TArray<int32> VertexMap;

		// copy vertices
		VertexMap.SetNum(Mesh.MaxVertexID());
		CollisionData.Vertices.Reserve(Mesh.VertexCount());
		for (int32 vid : Mesh.VertexIndicesItr())
		{
			VertexMap[vid] = CollisionData.Vertices.Add((FVector3f)Mesh.GetVertex(vid));
		}

		// copy triangles
		CollisionData.Indices.Reserve(Mesh.TriangleCount());
		const FDynamicMeshMaterialAttribute* MaterialAttrib = bCopyMaterialIDs && Mesh.HasAttributes() && Mesh.Attributes()->HasMaterialID() ? Mesh.Attributes()->GetMaterialID() : nullptr;
		if (MaterialAttrib)
		{
			CollisionData.MaterialIndices.Reserve(Mesh.TriangleCount());
		}
		
		for (int32 TID : Mesh.TriangleIndicesItr())
		{
			FIndex3i Tri = Mesh.GetTriangle(TID);
			FTriIndices Triangle;
			Triangle.v0 = VertexMap[Tri.A];
			Triangle.v1 = VertexMap[Tri.B];
			Triangle.v2 = VertexMap[Tri.C];

			// Filter out triangles which will cause physics system to emit degenerate-geometry warnings.
			const FVector3f& A = CollisionData.Vertices[Triangle.v0];
			const FVector3f& B = CollisionData.Vertices[Triangle.v1];
			const FVector3f& C = CollisionData.Vertices[Triangle.v2];
			if (!ChaosIsDegenTri(A, B, C))
			{
				CollisionData.Indices.Add(Triangle);

				if (MaterialAttrib)
				{
					int32 MaterialID = MaterialAttrib->GetValue(TID);
					uint16 ConvMaterialID = (MaterialID >= 0 && MaterialID <= TNumericLimits<uint16>::Max()) ? static_cast<uint16>(MaterialID) : (uint16)0;
					CollisionData.MaterialIndices.Add(ConvMaterialID);
				}
			}
		}
	}

	UE::Geometry::FTriangleMeshAdapterd GetCollisionMeshAdapter(FTriMeshCollisionData* CollisionData)
	{
		using namespace UE::Geometry;
		check(CollisionData);

		FTriangleMeshAdapterd Adapter;
		Adapter.GetTriangle = [CollisionData](int32 TID)
		{
			const FTriIndices& Inds = CollisionData->Indices[TID];
			return FIndex3i(Inds.v0, Inds.v1, Inds.v2);
		};
		int32 NumTris = CollisionData->Indices.Num();
		Adapter.IsTriangle = [NumTris](int32 TID) { return TID >= 0 && TID < NumTris; };
		Adapter.MaxTriangleID = [NumTris]() { return NumTris; };
		Adapter.TriangleCount = [NumTris]() { return NumTris; };
		int32 NumVerts = CollisionData->Vertices.Num();
		Adapter.IsVertex = [NumVerts](int32 VID) { return VID >= 0 && VID < NumVerts; };
		Adapter.MaxVertexID = [NumVerts]() { return NumVerts; };
		Adapter.VertexCount = [NumVerts]() { return NumVerts; };
		Adapter.GetVertex = [CollisionData](int32 VID)
		{
			return (FVector3d)CollisionData->Vertices[VID];
		};
		Adapter.GetChangeStamp = []() { return 0; }; // Not applicable here, but part of the adapter api
		return Adapter;
	}

	// If VertexWeights is not empty, will be added as a per-vertex weight layer on the returned mesh
	UE::Geometry::FDynamicMesh3 ConvertCollisionMeshToDynamicMesh(const FTriMeshCollisionData& MeshCollisionData,
		TConstArrayView<float> VertexWeights, const FName& WeightLayerName)
	{
		using namespace UE::Geometry;

		FDynamicMesh3 Result;
		for (FVector3f V : MeshCollisionData.Vertices)
		{
			Result.AppendVertex((FVector3d)V);
		}

		bool bHasMaterials = !MeshCollisionData.MaterialIndices.IsEmpty();
		const bool bHasWeights = !VertexWeights.IsEmpty();
		FDynamicMeshMaterialAttribute* MaterialIDs = nullptr;
		if (bHasMaterials || bHasWeights)
		{
			Result.EnableAttributes();
			// Enable attributes only for material IDs and density weights; disable UVs and normals
			Result.Attributes()->SetNumUVLayers(0);
			Result.Attributes()->SetNumNormalLayers(0);
			if (bHasMaterials)
			{
				Result.Attributes()->EnableMaterialID();
				MaterialIDs = Result.Attributes()->GetMaterialID();
			}
			if (bHasWeights)
			{
				// vertex weights must be 1:1 with input mesh vertices
				check(VertexWeights.Num() == MeshCollisionData.Vertices.Num());
				Result.Attributes()->SetNumWeightLayers(1);
				FDynamicMeshWeightAttribute* WeightLayer = Result.Attributes()->GetWeightLayer(0);
				WeightLayer->SetName(WeightLayerName);
				for (int32 VID = 0; VID < VertexWeights.Num(); ++VID)
				{
					WeightLayer->SetValue(VID, &VertexWeights[VID]);
				}
			}
		}
		for (int32 Idx = 0; Idx < MeshCollisionData.Indices.Num(); ++Idx)
		{
			FTriIndices TriInds = MeshCollisionData.Indices[Idx];
			FIndex3i Tri(TriInds.v0, TriInds.v1, TriInds.v2);
			int32 AddedTID = Result.AppendTriangle(Tri);
			if (AddedTID >= 0 && bHasMaterials)
			{
				MaterialIDs->SetValue(AddedTID, (int32)MeshCollisionData.MaterialIndices[Idx]);
			}
		}
		return Result;
	}

	// Convert mesh to a collision mesh, cutting triangles along physical material boundaries as needed.
	// @param OutVertexWeights If set, filled with DensityWeightChannel weights per collision mesh vertex. Assumes weight channel exists on input mesh.
	FTriMeshCollisionData CutAndConvertMeshToCollisionMesh(const UE::MeshPartition::FMeshData& Mesh, TConstArrayView<UPhysicalMaterial*> ReferencePhysicalMaterials,
		TConstArrayView<UE::MeshPartition::FPhysicalMaterialChannel> PhysicalMaterialChannels, bool bCut, double VertexSnapTolerance,
		const FName& DensityWeightChannel, TArray<float>* OutVertexWeights)
	{
		using namespace UE::Geometry;

		// Convert initial geometry
		FTriMeshCollisionData CollisionMesh;
		CollisionMesh.Vertices.Reserve(Mesh.VertexCount());
		if (OutVertexWeights)
		{
			OutVertexWeights->Reset();
			OutVertexWeights->Reserve(Mesh.VertexCount());
		}
		TArray<int32> CompactVertexMap;
		CompactVertexMap.Init(INDEX_NONE, Mesh.MaxVertexID());
		for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
		{
			if (Mesh.IsVertex(VID))
			{
				CompactVertexMap[VID] = CollisionMesh.Vertices.Add((FVector3f)Mesh.GetVertex(VID));
				if (OutVertexWeights)
				{
					OutVertexWeights->Add(Mesh.GetWeightLayerValue(DensityWeightChannel, VID));
				}
			}
		}
		TArray<int32> CompactTriangleMap;
		CompactTriangleMap.Init(INDEX_NONE, Mesh.MaxTriangleID());
		CollisionMesh.Indices.Reserve(Mesh.TriangleCount());
		auto ToCompactTriIndices = [&CompactVertexMap](const FIndex3i& Tri) -> FTriIndices
		{
			FTriIndices TriInds;
			TriInds.v0 = CompactVertexMap[Tri.A];
			TriInds.v1 = CompactVertexMap[Tri.B];
			TriInds.v2 = CompactVertexMap[Tri.C];
			return TriInds;
		};
		for (int32 TID = 0; TID < Mesh.MaxTriangleID(); ++TID)
		{
			if (Mesh.IsTriangle(TID))
			{
				FIndex3i Tri = Mesh.GetTriangle(TID);
				CompactTriangleMap[TID] = CollisionMesh.Indices.Add(ToCompactTriIndices(Tri));
			}
		}

		// Setup materials
		int32 DefaultMaterialIndex = 0;
		TArray<int32> ChannelToMaterialIndex;
		ChannelToMaterialIndex.SetNumZeroed(PhysicalMaterialChannels.Num());
		{
			TMap<UPhysicalMaterial*, int32> PhysicalMaterialMap;
			PhysicalMaterialMap.Reserve(ReferencePhysicalMaterials.Num());
			for (int32 Idx = 0; Idx < ReferencePhysicalMaterials.Num(); ++Idx)
			{
				UPhysicalMaterial* PhysMat = ReferencePhysicalMaterials[Idx];
				if (!PhysicalMaterialMap.Contains(PhysMat))
				{
					PhysicalMaterialMap.Add(PhysMat, Idx);
				}
			}
			for (int32 ChannelIdx = 0; ChannelIdx < PhysicalMaterialChannels.Num(); ++ChannelIdx)
			{
				int32* MatIdx = PhysicalMaterialMap.Find(PhysicalMaterialChannels[ChannelIdx].Material.Get());
				if (ensure(MatIdx))
				{
					ChannelToMaterialIndex[ChannelIdx] = *MatIdx;
				}
			}
		}

		// If the materials are all default, can leave the array empty, and early-out as there is nothing to cut
		if (PhysicalMaterialChannels.IsEmpty())
		{
			return CollisionMesh;
		}

		CollisionMesh.MaterialIndices.SetNumZeroed(CollisionMesh.Indices.Num());

		// We use the MeshIsoCurve multi-labeller to assign per-triangle materials

		MeshIsoCurve::FMultiLabelIsoCurveAdapter CurveAdapter;
		// TODO: expose options for how the layer weights are combined
		// Normalize Per Layer will sequentially renormalize with each new layer, so their combined weight is 1, unless they are all zero in which case the default will still be used
		constexpr bool bNormalizePerLayer = true;
		// Adapter method to get the weight of a specific material
		CurveAdapter.GetVertexLabelWeight = [&Mesh, &PhysicalMaterialChannels, &ChannelToMaterialIndex, bNormalizePerLayer](int32 VID, int32 TargetMatIdx) -> float
		{
			float TrackedWeight = 0.f;
			bool bIsDefault = true;
			for (int32 Idx = 0; Idx < PhysicalMaterialChannels.Num(); ++Idx)
			{
				if (Mesh.HasWeightLayer(PhysicalMaterialChannels[Idx].ChannelName))
				{
					float LayerWeight = FMath::Clamp(Mesh.GetWeightLayerValue(PhysicalMaterialChannels[Idx].ChannelName, VID), 0.f, 1.f);
					if (LayerWeight >= PhysicalMaterialChannels[Idx].MinimumCollisionRelevanceWeight)
					{
						bIsDefault = false;
						int32 MatIdx = ChannelToMaterialIndex[Idx];
						if (bNormalizePerLayer)
						{
							TrackedWeight = (1 - LayerWeight) * TrackedWeight;
						}
						if (TargetMatIdx == MatIdx)
						{
							TrackedWeight += LayerWeight;
						}
					}
				}
			}
			if (bIsDefault)
			{
				return TargetMatIdx == 0 ? 1.f : 0.f;
			}
			return TrackedWeight;
		};
		// Adapter method to get the material w/ the highest weight
		CurveAdapter.LabelVertex = [&Mesh, &PhysicalMaterialChannels, &ChannelToMaterialIndex, bNormalizePerLayer](int32 VID, float& OutWeight)
		{
			int32 BestMatIdx = 0;
			float BestLayerWeight = 0.f;
			for (int32 Idx = 0; Idx < PhysicalMaterialChannels.Num(); ++Idx)
			{
				float LayerWeight = 0.f;
				if (Mesh.HasWeightLayer(PhysicalMaterialChannels[Idx].ChannelName))
				{
					LayerWeight = FMath::Clamp(Mesh.GetWeightLayerValue(PhysicalMaterialChannels[Idx].ChannelName, VID), 0.f, 1.f);
					// Ignore weight if it is less than the relevance threshold
					if (LayerWeight < PhysicalMaterialChannels[Idx].MinimumCollisionRelevanceWeight)
					{
						LayerWeight = 0.f;
					}
				}
				if (bNormalizePerLayer)
				{
					// renormalize the best weight w/ the new layer's weight
					BestLayerWeight = BestLayerWeight * (1.f - LayerWeight);
				}
				if (LayerWeight > BestLayerWeight)
				{
					BestLayerWeight = LayerWeight;
					BestMatIdx = ChannelToMaterialIndex[Idx];
				}
			}
			OutWeight = BestLayerWeight;
			return BestMatIdx;
		};
		// Use default cutting methods (linearly interpolating weights)
		CurveAdapter.SetDefaultFindCutFunctions(CurveAdapter.GetVertexLabelWeight);

		MeshIsoCurve::FMeshUpdateAdapter UpdateAdapter;
		UpdateAdapter.AddInterpolatedEdgeVertex = [&CollisionMesh, &CompactVertexMap, OutVertexWeights](int32 A, int32 B, double T)
		{
			FVector3f InterpV = (FVector3f)FMath::LerpStable(CollisionMesh.Vertices[CompactVertexMap[A]], CollisionMesh.Vertices[CompactVertexMap[B]], (float)T);
			if (OutVertexWeights)
			{
				const float InterpWeight = FMath::LerpStable((*OutVertexWeights)[CompactVertexMap[A]], (*OutVertexWeights)[CompactVertexMap[B]], (float)T);
				OutVertexWeights->Add(InterpWeight);
			}
			return CompactVertexMap.Add(CollisionMesh.Vertices.Add(InterpV));
		};
		UpdateAdapter.AddInterpolatedTriangleVertex = [&CollisionMesh, &CompactVertexMap, OutVertexWeights](FIndex3i Tri, FVector3d Bary)
		{
			const FVector3f& A = CollisionMesh.Vertices[CompactVertexMap[Tri.A]];
			const FVector3f& B = CollisionMesh.Vertices[CompactVertexMap[Tri.B]];
			const FVector3f& C = CollisionMesh.Vertices[CompactVertexMap[Tri.C]];
			FVector3f Baryf = (FVector3f)Bary;
			FVector3f InterpV = A * Baryf.X + B * Baryf.Y + C * Baryf.Z;
			if (OutVertexWeights)
			{
				const float InterpWeight = 
					  (*OutVertexWeights)[CompactVertexMap[Tri.A]] * Baryf.X
					+ (*OutVertexWeights)[CompactVertexMap[Tri.B]] * Baryf.Y
					+ (*OutVertexWeights)[CompactVertexMap[Tri.C]] * Baryf.Z;
				OutVertexWeights->Add(InterpWeight);
			}
			return CompactVertexMap.Add(CollisionMesh.Vertices.Add(InterpV));
		};
		auto ToTriLabel = [](int32 InLabel) -> uint16
		{
			if (!ensureMsgf(InLabel >= 0 && InLabel < TNumericLimits<uint16>::Max(), TEXT("Triangle label outside of supported range: %d"), InLabel))
			{
				InLabel = 0;
			}
			return static_cast<uint16>(InLabel);
		};
		UpdateAdapter.LabelTriangle = [&CollisionMesh, &CompactTriangleMap, &ToTriLabel](int32 TID, int32 Label)
		{
			CollisionMesh.MaterialIndices[CompactTriangleMap[TID]] = ToTriLabel(Label);
		};
		UpdateAdapter.ReplaceTriangle = [&CollisionMesh, &CompactTriangleMap, &ToCompactTriIndices, &ToTriLabel]
		(int32 ReplaceTriID, TConstArrayView<FIndex3i> NewTris, TConstArrayView<int32> NewTriLabels)
		{
			checkSlow(NewTris.Num() == NewTriLabels.Num());
			if (NewTris.IsEmpty())
			{
				return;
			}
			int32 CompactReplaceTID = CompactTriangleMap[ReplaceTriID];
			CollisionMesh.Indices[CompactReplaceTID] = ToCompactTriIndices(NewTris[0]);
			CollisionMesh.MaterialIndices[CompactReplaceTID] = ToTriLabel(NewTriLabels[0]);
			for (int32 Idx = 1; Idx < NewTris.Num() && Idx < NewTriLabels.Num(); ++Idx)
			{
				CollisionMesh.Indices.Add(ToCompactTriIndices(NewTris[Idx]));
				CollisionMesh.MaterialIndices.Add(ToTriLabel(NewTriLabels[Idx]));
			}
		};

		// Reference the original FMeshData mesh for its weight data
		UE::Geometry::TMeshWrapperAdapterd<const MeshPartition::FMeshData> InputAdapter(&Mesh);
		MeshIsoCurve::FMultiLabelCutSettings Settings;
		Settings.SnapToExistingTolerance = VertexSnapTolerance;
		Settings.bNeverCut = !bCut;
		MeshIsoCurve::MultiLabelCut(InputAdapter, CurveAdapter, UpdateAdapter, Settings);

		return CollisionMesh;
	}

	// Compact material indices in collision data to just those actually used in the mesh, and populate the output materials array
	void CompactMaterialIndices(FTriMeshCollisionData& CollisionData, TConstArrayView<UPhysicalMaterial*> ReferencePhysicalMaterials, TArray<TObjectPtr<UPhysicalMaterial>>& ResultMaterials)
	{
		ResultMaterials.Reset();

		// Early-out if we only have one material
		if (ReferencePhysicalMaterials.Num() <= 1)
		{
			// We expect there should at least be one reference material (the default material)
			if (ensure(!ReferencePhysicalMaterials.IsEmpty()))
			{
				ResultMaterials.Add(ReferencePhysicalMaterials[0]);
			}
			CollisionData.MaterialIndices.Empty();
		}
		if (CollisionData.MaterialIndices.IsEmpty())
		{
			return;
		}

		// Note CollisionData.MaterialIndices is set via CutAndConvertMeshToCollisionMesh's LabelVertex method, which only sets values in range [0, PhysicalMaterialChannels.Num()+1),
		// so we should not have material indices outside this range
		TArray<bool> FoundMaterials;
		FoundMaterials.SetNumZeroed(ReferencePhysicalMaterials.Num());
		int32 MaxMaterialID = -1;
		for (uint16& ID : CollisionData.MaterialIndices)
		{
			if (!ensureMsgf(FoundMaterials.IsValidIndex(ID), TEXT("Found invalid Physical Material Index %d; setting to default physical material instead"), (int32)ID))
			{
				ID = 0;
			}
			FoundMaterials[ID] = true;
			MaxMaterialID = FMath::Max((int32)ID, MaxMaterialID);
		}
		int32 FoundNum = 0;
		TArray<uint16> Remap;
		Remap.SetNumZeroed(ReferencePhysicalMaterials.Num());
		for (int32 Idx = 0; Idx < FoundMaterials.Num(); ++Idx)
		{
			if (FoundMaterials[Idx])
			{
				Remap[Idx] = static_cast<uint16>(FoundNum++);
				ResultMaterials.Add(ReferencePhysicalMaterials[Idx]);
			}
		}

		if (FoundNum <= 1)
		{
			// don't need an array for the no/single material case
			CollisionData.MaterialIndices.Empty();
		}
		else
		{
			// remap material array indices
			for (uint16& MatID : CollisionData.MaterialIndices)
			{
				MatID = Remap[MatID];
			}
		}
	}

	TArray<UPhysicalMaterial*> GetReferencePhysicalMaterials(UPhysicalMaterial* InDefaultPhysicalMaterial, TConstArrayView<UE::MeshPartition::FPhysicalMaterialChannel> InPhysicalMaterialChannels)
	{
		TSet<UPhysicalMaterial*> MatSet;
		// Note: TSet preserves ordering when no Remove calls are made, so default material will remain at index 0
		MatSet.Add(InDefaultPhysicalMaterial);
		for (const UE::MeshPartition::FPhysicalMaterialChannel& Channel : InPhysicalMaterialChannels)
		{
			MatSet.Add(Channel.Material.Get());
		}
		return MatSet.Array();
	}

	// @return For each vertex of CollisionMesh, the normal of its triangle that faces furthest from +Z. Zero for a vertex with no triangle.
	TArray<FVector3f> GetSteepestTriangleNormals(const FTriMeshCollisionData& CollisionMesh)
	{
		using namespace UE::Geometry;

		TArray<FVector3f> Normals;
		Normals.SetNumZeroed(CollisionMesh.Vertices.Num());
		TArray<double> UpDots;
		UpDots.Init(TNumericLimits<double>::Max(), CollisionMesh.Vertices.Num());
		for (const FTriIndices& Triangle : CollisionMesh.Indices)
		{
			const FVector3d Normal = VectorUtil::Normal((FVector3d)CollisionMesh.Vertices[Triangle.v0], (FVector3d)CollisionMesh.Vertices[Triangle.v1], (FVector3d)CollisionMesh.Vertices[Triangle.v2]);
			if (Normal.IsZero())
			{
				continue;
			}
			const double UpDot = Normal.Z;
			for (int32 VID : { Triangle.v0, Triangle.v1, Triangle.v2 })
			{
				if (UpDot < UpDots[VID])
				{
					UpDots[VID] = UpDot;
					Normals[VID] = (FVector3f)Normal;
				}
			}
		}
		return Normals;
	}

	// Moves the simplified collision mesh outward to contain the surface points on steep surfaces.
	// SurfacePositions are the vertices of the unsimplified collision mesh. SurfaceNormals are their normals from GetSteepestTriangleNormals.
	void OffsetCollisionToContainSurface(FTriMeshCollisionData& CollisionMesh, TConstArrayView<FVector3f> SurfacePositions, TConstArrayView<FVector3f> SurfaceNormals,
		const UE::MeshPartition::Collision::FCollisionSimplificationSettings& Settings)
	{
		using namespace UE::Geometry;
		check(SurfacePositions.Num() == SurfaceNormals.Num());

		const float FadeInFromAngle = FMath::Min(Settings.ContainSurfaceFadeInFromNormalAngle, Settings.ContainSurfaceFadeInToNormalAngle);
		const float FadeInToAngle = FMath::Max(Settings.ContainSurfaceFadeInFromNormalAngle, Settings.ContainSurfaceFadeInToNormalAngle);
		const float FadeOutFromAngle = FMath::Min(Settings.ContainSurfaceFadeOutFromNormalAngle, Settings.ContainSurfaceFadeOutToNormalAngle);
		const float FadeOutToAngle = FMath::Max(Settings.ContainSurfaceFadeOutFromNormalAngle, Settings.ContainSurfaceFadeOutToNormalAngle);
		const FVector2d FadeInCosRange(CosDegrees(FadeInToAngle), CosDegrees(FadeInFromAngle));
		const FVector2d FadeOutCosRange(CosDegrees(FadeOutToAngle), CosDegrees(FadeOutFromAngle));
		// @return 0 up to the fade in From angle, 1 between the fade in To and fade out From angles, 0 from the fade out To angle
		auto GetSteepness = [&FadeInCosRange, &FadeOutCosRange](double NormalZ) -> double
		{
			const double FadeIn = FMath::GetMappedRangeValueClamped<double>(FadeInCosRange, { 1., 0. }, NormalZ);
			const double FadeOut = FMath::GetMappedRangeValueClamped<double>(FadeOutCosRange, { 0., 1. }, NormalZ);
			return FMath::Min(FadeIn, FadeOut);
		};
		const double Amount = (double)Settings.ContainSurfaceAmount;
		const double Margin = (double)Settings.ContainSurfaceMargin;

		FOffsetMeshToContainPoints OffsetOp;
		OffsetOp.MaxOffset = (double)Settings.ContainSurfaceMaxOffset;
		// Ignore surface points further away than collision can move. A point inside collision can be up to Margin away and still need a move.
		OffsetOp.MaxPointDistance = FMath::Max(OffsetOp.MaxOffset, Margin);
		// Keep the boundary matching neighboring sections
		OffsetOp.bFixBoundaryVertices = true;
		// Only move collision triangles that are steep themselves
		OffsetOp.TriangleContainScaleF = [&CollisionMesh, &GetSteepness](int32 TID)
		{
			const FTriIndices& Triangle = CollisionMesh.Indices[TID];
			return GetSteepness(VectorUtil::Normal((FVector3d)CollisionMesh.Vertices[Triangle.v0], (FVector3d)CollisionMesh.Vertices[Triangle.v1], (FVector3d)CollisionMesh.Vertices[Triangle.v2]).Z);
		};
		TArray<FVector3d> MovedPositions;
		OffsetOp.Apply(GetCollisionMeshAdapter(&CollisionMesh), MovedPositions, SurfacePositions.Num(), [&SurfacePositions, &SurfaceNormals, &GetSteepness, Amount, Margin](int32 PointIndex) -> FOffsetMeshToContainPoints::FPoint
		{
			FOffsetMeshToContainPoints::FPoint Point{ (FVector3d)SurfacePositions[PointIndex], (FVector3d)SurfaceNormals[PointIndex] };
			Point.Margin = Margin;
			Point.ContainFraction = 0.;
			if (!Point.Normal.IsZero())
			{
				Point.ContainFraction = Amount * GetSteepness(Point.Normal.Z);
			}
			return Point;
		});

		for (int32 VID = 0; VID < CollisionMesh.Vertices.Num(); ++VID)
		{
			CollisionMesh.Vertices[VID] = (FVector3f)MovedPositions[VID];
		}
		UE_LOGF(LogMegaMeshEditor, Verbose, "ConvertMeshToComplexCollision: Moved %d of %d collision verts outward to contain the surface, %d stopped at the max offset",
			OffsetOp.NumMovedVertices, CollisionMesh.Vertices.Num(), OffsetOp.NumClampedVertices);
	}
}


namespace UE::MeshPartition::Collision
{
	void FCollisionSimplificationSettings::GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const
	{
		Dependencies += bSimplifyCollision;
		Dependencies += bCutMeshAlongMaterialBoundaries;
		Dependencies += MaterialBoundaryCutSnapTolerance;
		if (bSimplifyCollision)
		{	
			Dependencies += MaterialBoundaryDistanceTolerance;
			Dependencies += SimplifyMethod;
			Dependencies += EdgeLength;
			Dependencies += ErrorTolerance;
			Dependencies += bOverrideErrorToleranceBelowWorldZ;
			Dependencies += WorldZThreshold;
			Dependencies += ErrorToleranceBelowWorldZ;
			Dependencies += bScaleAccuracyViaNormal;
			Dependencies += LocalAccuracyScale;
			Dependencies += ScaleToMinNormalAngle;
			Dependencies += ScaleFromMaxNormalAngle;
			Dependencies += ScaleAccuracyNormalDirection;
			if (HasDensityWeightEffect())
			{
				Dependencies += DensityWeightChannelName;
				Dependencies += AccuracyScaleAtZeroWeight;
				Dependencies += AccuracyScaleAtFullWeight;
				Dependencies += CombineWithNormalScale;
			}
			if (ContainSurfaceAmount > 0.f)
			{
				Dependencies += ContainSurfaceAmount;
				Dependencies += ContainSurfaceFadeInFromNormalAngle;
				Dependencies += ContainSurfaceFadeInToNormalAngle;
				Dependencies += ContainSurfaceFadeOutFromNormalAngle;
				Dependencies += ContainSurfaceFadeOutToNormalAngle;
				Dependencies += ContainSurfaceMaxOffset;
				Dependencies += ContainSurfaceMargin;
				// Version key for the contain surface pass, to be bumped with changes to it
				static FGuid ContainSurfaceVersionKey(TEXT("aeaafc19-3884-4d8f-9db5-8ab663d6a56e"));
				Dependencies += ContainSurfaceVersionKey;
			}
			// Version key to allow experimentation w/ the underlying methods, to be bumped with algorithm changes
			static constexpr FGuid SimplificationVersionKey(TEXT("eca20698-b25e-4e08-8e93-887db53263fd"));
			Dependencies += SimplificationVersionKey;
		}
	}

	void ConvertMeshToCollisionData(const FMeshData& Mesh, FMeshPartitionCollisionData& CollisionData, const FMeshToCollisionSettings& Settings)
	{
		using namespace UE::Geometry;
		using namespace UE::MeshPartitionCollisionGenerationLocals;

		CollisionData.Mesh.Emplace();
		FTriMeshCollisionData& MeshCollisionData = *CollisionData.Mesh;

		const FCollisionSimplificationSettings& SimplifySettings = Settings.SimplificationSettings;
		const bool bApplyQEMSimplify = SimplifySettings.bSimplifyCollision &&
			SimplifySettings.SimplifyMethod == UE::MeshPartition::Collision::ECollisionSimplificationMethod::QEM;
		const bool bApplyClusterSimplify = SimplifySettings.bSimplifyCollision &&
			SimplifySettings.SimplifyMethod == UE::MeshPartition::Collision::ECollisionSimplificationMethod::Cluster &&
			SimplifySettings.EdgeLength > 0;

		TArray<UPhysicalMaterial*> ReferencePhysicalMaterials = GetReferencePhysicalMaterials(Settings.DefaultPhysicalMaterial, Settings.PhysicalMaterialChannels);

		TArray<float> DensityWeights;
		bool bUseDensityWeights = false;
		if ((bApplyQEMSimplify || bApplyClusterSimplify) && SimplifySettings.HasDensityWeightEffect())
		{
			bUseDensityWeights = Mesh.HasWeightLayer(SimplifySettings.DensityWeightChannelName);
			UE_CLOGF(!bUseDensityWeights, LogMegaMeshEditor, Verbose, "ConvertMeshToCollisionData: density weight channel '%ls' is not on this mesh; collision accuracy will not be weighted",
				*SimplifySettings.DensityWeightChannelName.ToString());
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ConvertMeshToCollisionData::InitialCutConvert);
			
			double Time = 0.0;
			FDurationTimer Timer(Time);
			Timer.Start();
			
			MeshCollisionData = CutAndConvertMeshToCollisionMesh(Mesh, ReferencePhysicalMaterials, Settings.PhysicalMaterialChannels, 
				Settings.SimplificationSettings.bCutMeshAlongMaterialBoundaries, Settings.SimplificationSettings.MaterialBoundaryCutSnapTolerance,
				SimplifySettings.DensityWeightChannelName, bUseDensityWeights ? &DensityWeights : nullptr);
			
			Timer.Stop();
			UE_LOGF(LogMegaMeshEditor, Verbose, "CutConvertMeshToComplexCollision: Prepared collision data, %.2f seconds, %d verts / %d tris", Time, MeshCollisionData.Vertices.Num(), MeshCollisionData.Indices.Num());
		}

		const bool bContainSurface = SimplifySettings.ContainSurfaceAmount > 0.f && (bApplyQEMSimplify || bApplyClusterSimplify);
		// Vertices of the unsimplified collision mesh
		TArray<FVector3f> SurfacePositions;
		TArray<FVector3f> SurfaceNormals;
		if (bContainSurface)
		{
			SurfacePositions = MeshCollisionData.Vertices;
			SurfaceNormals = GetSteepestTriangleNormals(MeshCollisionData);
		}

		if (bApplyQEMSimplify)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ConvertMeshToCollisionData::QEMSimplify);

			double Time = 0.0;
			FDurationTimer Timer(Time);
			Timer.Start();
			FDynamicMesh3 DMesh = ConvertCollisionMeshToDynamicMesh(MeshCollisionData,
				bUseDensityWeights ? TConstArrayView<float>(DensityWeights) : TConstArrayView<float>(), SimplifySettings.DensityWeightChannelName);
			
			FQEMSimplifyMeshOptions Options;
			// Fully qualified to disambiguate from UE::MeshPartition::SimplifyDynamicMesh, also visible here.
			UE::MeshPartitionCollisionGenerationLocals::SimplifyDynamicMesh<FQEMSimplification>(DMesh, Settings.SimplificationSettings, Settings.LocalToWorld);
			DynamicMeshToCollisionMeshData(DMesh, MeshCollisionData, true);

			Timer.Stop();
			float ReducedVertPct = Mesh.VertexCount() ? 100.0f * (float)MeshCollisionData.Vertices.Num() / (float)Mesh.VertexCount() : 0.f;
			float ReducedTriPct = Mesh.TriangleCount() ? 100.0f * (float)MeshCollisionData.Indices.Num() / (float)Mesh.TriangleCount() : 0.f;
			UE_LOGF(LogMegaMeshEditor, Display, "ConvertMeshToComplexCollision: QEM simplified collision data, %.2f seconds, Initial: %d verts / %d tris, Simplified: %d (%.1f%%) verts / %d (%.1f%%) tris",
				Time, Mesh.VertexCount(), Mesh.TriangleCount(), MeshCollisionData.Vertices.Num(), ReducedVertPct, MeshCollisionData.Indices.Num(), ReducedTriPct);
		}
		else if (bApplyClusterSimplify)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ConvertMeshToCollisionData::ClusterSimplify);

			double Time = 0.0;
			FDurationTimer Timer(Time);
			Timer.Start();

			FTriMeshCollisionData UnsimplifiedMesh = MoveTemp(MeshCollisionData);
			UE::Geometry::FTriangleMeshAdapterd InputAdapter = GetCollisionMeshAdapter(&UnsimplifiedMesh);
			
			// Compute vertex normals to use for local target length scaling
			TArray<FVector3f> VertexNormals;
			VertexNormals.SetNumUninitialized(UnsimplifiedMesh.Vertices.Num());
			Geometry::MeshNormals::ComputeVertexNormals(InputAdapter, VertexNormals, true);
			
			// reset the target mesh collision data, to be filled w/ simplified mesh
			MeshCollisionData = FTriMeshCollisionData();

			UE::Geometry::MeshClusterSimplify::FResultMeshAdapter ResultAdapter;

			// Use FResultMeshAdapter to write directly to the FTriMeshCollisionData
			MeshCollisionData.Vertices.Reserve(Mesh.VertexCount() / 2);
			MeshCollisionData.Indices.Reserve(Mesh.TriangleCount() / 2);
			ResultAdapter.AppendVertex = [&MeshCollisionData](FVector3d V) -> int32 { return MeshCollisionData.Vertices.Add(FVector3f(V));  };
			ResultAdapter.Clear = [&MeshCollisionData]() { MeshCollisionData.Vertices.Empty(); MeshCollisionData.Indices.Empty(); };
			ResultAdapter.GetVertex = [&MeshCollisionData](int32 VID) -> FVector3d { return (FVector3d)MeshCollisionData.Vertices[VID]; };
			ResultAdapter.AppendTriangle = [&MeshCollisionData](UE::Geometry::FIndex3i T)-> int32
			{
				FTriIndices TI;
				TI.v0 = T.A;
				TI.v1 = T.B;
				TI.v2 = T.C;
				return MeshCollisionData.Indices.Add(TI);
			};
			ResultAdapter.GetTriangle = [&MeshCollisionData](int32 TID) -> UE::Geometry::FIndex3i
			{
				FTriIndices TI = MeshCollisionData.Indices[TID];
				return { TI.v0, TI.v1, TI.v2 };
			};
			ResultAdapter.TransferPerTriangleAttributes = 
			[&UnsimplifiedMesh, &MeshCollisionData](TConstArrayView<int32> ResultToSourceTriangleID)
			{
				if (UnsimplifiedMesh.MaterialIndices.IsEmpty())
				{
					return;
				}

				MeshCollisionData.MaterialIndices.SetNumZeroed(ResultToSourceTriangleID.Num());
				for (int32 ResultTID = 0; ResultTID < ResultToSourceTriangleID.Num(); ++ResultTID)
				{
					int32 SourceTID = ResultToSourceTriangleID[ResultTID];
					if (SourceTID > -1)
					{
						MeshCollisionData.MaterialIndices[ResultTID] = UnsimplifiedMesh.MaterialIndices[SourceTID];
					}
				}
			};

			UE::Geometry::MeshClusterSimplify::FSimplifyOptions SimplifyOptions;
			SimplifyOptions.PreserveEdges.SetSeamConstraints(UE::Geometry::MeshClusterSimplify::FSimplifyOptions::EConstraintLevel::Free);
			SimplifyOptions.bTransferAttributes = !UnsimplifiedMesh.MaterialIndices.IsEmpty();
			SimplifyOptions.TargetEdgeLength = SimplifySettings.EdgeLength;
			check(!bUseDensityWeights || DensityWeights.Num() == UnsimplifiedMesh.Vertices.Num());
			// this scale is per-vertex rather than per-edge, but otherwise resolves the same way as FAccuracyScales::GetLocalScale
			const FNormalAccuracyScale NormalScale(SimplifySettings);
			SimplifyOptions.OptionalTargetEdgeLengthScale = [&VertexNormals, &SimplifySettings, &DensityWeights, bUseDensityWeights, &NormalScale](int32 VID)
				{
					const double ScaleFromWeight = bUseDensityWeights ? SimplifySettings.GetAccuracyScaleForWeight(DensityWeights[VID]) : 1.;
					const double ScaleFromNormal = NormalScale.bEnabled ? NormalScale.Get(VertexNormals[VID]) : 1.;
					const double AccuracyScale = CombineAccuracyScales(ScaleFromNormal, NormalScale.bEnabled,
						ScaleFromWeight, bUseDensityWeights, SimplifySettings.CombineWithNormalScale);
					// invert metric scales to get target length scale
					return (AccuracyScale > 0.) ? 1. / AccuracyScale : 1.;
				};
			bool bRet = UE::Geometry::MeshClusterSimplify::Simplify(InputAdapter, ResultAdapter, SimplifyOptions);
			ensure(bRet);

			Timer.Stop();
			float ReducedVertPct = Mesh.VertexCount() ? 100.0f * (float)MeshCollisionData.Vertices.Num() / (float)Mesh.VertexCount() : 0.f;
			float ReducedTriPct = Mesh.TriangleCount() ? 100.0f * (float)MeshCollisionData.Indices.Num() / (float)Mesh.TriangleCount() : 0.f;
			UE_LOGF(LogMegaMeshEditor, Display, "ConvertMeshToComplexCollision: Prepared simplified collision data with edge length %f, %.2f seconds, Initial: %d verts / %d tris, Simplified: %d (%.1f%%) verts / %d (%.1f%%) tris",
				SimplifyOptions.TargetEdgeLength, Time, Mesh.VertexCount(), Mesh.TriangleCount(), MeshCollisionData.Vertices.Num(), ReducedVertPct, MeshCollisionData.Indices.Num(), ReducedTriPct);
		}
		else
		{
			// No simplification to apply

			UE_LOGF(LogMegaMeshEditor, Verbose, "ConvertMeshToComplexCollision: Prepared collision data. %d verts / %d tris", MeshCollisionData.Vertices.Num(), MeshCollisionData.Indices.Num());
		}

		if (bContainSurface)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ConvertMeshToCollisionData::ContainSurface);
			OffsetCollisionToContainSurface(MeshCollisionData, SurfacePositions, SurfaceNormals, SimplifySettings);
			RemoveDegenerateTriangles(MeshCollisionData);
		}

		// Compact the material IDs, transferring any used physical materials to the result
		CompactMaterialIndices(MeshCollisionData, ReferencePhysicalMaterials, CollisionData.PhysicalMaterials);

		// Apply general settings
		MeshCollisionData.bFastCook = Settings.bFastCook;
		MeshCollisionData.bDisableActiveEdgePrecompute = Settings.bDisableActiveEdgePrecompute;
		MeshCollisionData.bReducedMemoryRepresentation = true;

		// note default winding for physics meshes is opposite of winding, so this flag lets us build the mesh w/ the render mesh's triangle winding
		MeshCollisionData.bFlipNormals = true;
	}

} // namespace UE::MeshPartition::Collision