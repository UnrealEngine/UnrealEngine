// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshResizing/RBFInterpolation.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GroomBindingBuilder.h"
#include "GroomRBFDeformer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RBFInterpolation)

namespace UE::MeshResizing
{
	namespace Private
	{
		static void UpdateInterpolationData(const GroomBinding_RBFWeighting::FPointsSampler& PointsSampler, const GroomBinding_RBFWeighting::FWeightsBuilder& InterpolationWeights, FMeshResizingRBFInterpolationData& OutData)
		{
			OutData.SampleIndices = PointsSampler.SampleIndices;
			OutData.SampleRestPositions = PointsSampler.SamplePositions;
			OutData.InterpolationWeights = InterpolationWeights.InverseEntries;
		}

		// From GroomRBFDeformer
		static void UpdateMeshSamples(const TArray<FVector3f>& TargetPositions, const FMeshResizingRBFInterpolationData& InterpolationData, TArray<FVector3f>& OutSampleDeformations)
		{
			const uint32 MaxSampleCount = TargetPositions.Num();
			check(MaxSampleCount == InterpolationData.SampleIndices.Num());
			check(MaxSampleCount == InterpolationData.SampleRestPositions.Num());

			const uint32 EntryCount = FGroomRBFDeformer::GetEntryCount(MaxSampleCount);
			OutSampleDeformations.SetNum(EntryCount);

			for (uint32 SampleIndex = 0; SampleIndex < EntryCount; ++SampleIndex)
			{
				uint32 WeightsOffset = SampleIndex * EntryCount;
				FVector3f SampleDeformation(FVector3f::ZeroVector);
				for (uint32 Index = 0; Index < MaxSampleCount; ++Index, ++WeightsOffset)
				{
					SampleDeformation += InterpolationData.InterpolationWeights[WeightsOffset] * (TargetPositions[Index] - InterpolationData.SampleRestPositions[Index]);
				}
				OutSampleDeformations[SampleIndex] = SampleDeformation;
			}
		}

		// From GroomRBFDeformer
		static void ApplyRBFDeformation(const FMeshResizingRBFInterpolationData& InterpolationData, const TArray<FVector3f>& SampleDeformations, bool bInterpolateNormals, UE::Geometry::FDynamicMesh3& DeformingMesh)
		{
			const uint32 SampleCount = InterpolationData.SampleRestPositions.Num();
			check(SampleCount + 4 == SampleDeformations.Num());

			TArray<UE::Geometry::FDynamicMeshNormalOverlay*> NormalOverlays;
			if (bInterpolateNormals)
			{
				const int32 NumNormalLayers = DeformingMesh.Attributes() ? DeformingMesh.Attributes()->NumNormalLayers() : 0;
				NormalOverlays.Reserve(NumNormalLayers);

				for (int32 NormalLayerId = 0; NormalLayerId < NumNormalLayers; ++NormalLayerId)
				{
					if (UE::Geometry::FDynamicMeshNormalOverlay* const Overlay = DeformingMesh.Attributes()->GetNormalLayer(NormalLayerId))
					{
						NormalOverlays.Emplace(Overlay);
					}
				}
			}

			for (const int32 VertexIndex : DeformingMesh.VertexIndicesItr())
			{
				auto DeformPoint = [SampleCount, &SampleDeformations, &InterpolationData](const FVector3f& RestControlPoint)
					{
						FVector3f ControlPoint = RestControlPoint;
						for (uint32 SampleIndex = 0; SampleIndex < SampleCount; ++SampleIndex)
						{
							const FVector3f PositionDelta = RestControlPoint - InterpolationData.SampleRestPositions[SampleIndex];
							const float FunctionValue = FMath::Sqrt(FVector3f::DotProduct(PositionDelta, PositionDelta) + 1);
							ControlPoint += FunctionValue * SampleDeformations[SampleIndex];
						}
						ControlPoint += SampleDeformations[SampleCount];
						ControlPoint += SampleDeformations[SampleCount + 1] * RestControlPoint.X;
						ControlPoint += SampleDeformations[SampleCount + 2] * RestControlPoint.Y;
						ControlPoint += SampleDeformations[SampleCount + 3] * RestControlPoint.Z;

						return ControlPoint;
					};

				const FVector3f RestPoint(FVector3f(DeformingMesh.GetVertexRef(VertexIndex)));
				const FVector3f DeformedPoint = DeformPoint(RestPoint);

				DeformingMesh.SetVertex(VertexIndex, FVector3d(DeformedPoint));

				for (UE::Geometry::FDynamicMeshNormalOverlay* const Overlay : NormalOverlays)
				{
					Overlay->EnumerateVertexElements(VertexIndex,
						[&RestPoint, &DeformedPoint, &DeformPoint, Overlay](int32 TriangleID, int32 ElementID, const FVector3f& Normal)
						{
							const FVector3f RestNormalEnd = RestPoint + Normal;
							const FVector3f DeformedNormalEnd = DeformPoint(RestNormalEnd);
							const FVector3f DeformedNorml = (DeformedNormalEnd - DeformedPoint).GetSafeNormal();
							Overlay->SetElement(ElementID, DeformedNorml);
							return true;
						}
					);
				}
			}
		}		
	}

	void FRBFInterpolation::GenerateWeights(const UE::Geometry::FDynamicMesh3& BaseMesh, int32 NumInterpolationPoints, FMeshResizingRBFInterpolationData& OutData)
	{
		// Groom binding sampler expects points to be a contiguous array of FVector3f. Just copy that way for now.
		TArray<FVector3f> Positions;
		Positions.Reserve(BaseMesh.VertexCount());
		for (const int32 VertexIndex : BaseMesh.VertexIndicesItr())
		{
			Positions.Emplace(FVector3f(BaseMesh.GetVertexRef(VertexIndex)));
		}

		// Consider all points to be valid for now
		TArray<bool> ValidPoints;
		ValidPoints.Init(true, BaseMesh.VertexCount());

		GroomBinding_RBFWeighting::FPointsSampler PointsSampler(ValidPoints, Positions.GetData(), NumInterpolationPoints);
		const uint32 SampleCount = PointsSampler.SamplePositions.Num();
		GroomBinding_RBFWeighting::FWeightsBuilder InterpolationWeights(SampleCount, SampleCount, PointsSampler.SamplePositions.GetData(), PointsSampler.SamplePositions.GetData());
		Private::UpdateInterpolationData(PointsSampler, InterpolationWeights, OutData);
	}

	void FRBFInterpolation::DeformPoints(const TArray<FVector3f>& TargetPositions, const FMeshResizingRBFInterpolationData& InterpolationData, bool bInterpolateNormals, UE::Geometry::FDynamicMesh3& DeformingMesh)
	{
		TArray<FVector3f> SampleDeformations;
		Private::UpdateMeshSamples(TargetPositions, InterpolationData, SampleDeformations);
		Private::ApplyRBFDeformation(InterpolationData, SampleDeformations, bInterpolateNormals, DeformingMesh);
	}
}