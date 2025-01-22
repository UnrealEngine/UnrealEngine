// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshResizing/RBFInterpolation.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GroomBindingBuilder.h"
#include "GroomRBFDeformer.h"

namespace UE::MeshResizing
{
	namespace Private
	{
		static void UpdateInterpolationData(const GroomBinding_RBFWeighting::FPointsSampler& PointsSampler, const GroomBinding_RBFWeighting::FWeightsBuilder& InterpolationWeights, FRBFInterpolation::FInterpolationData& OutData)
		{
			OutData.SampleIndices = PointsSampler.SampleIndices;
			OutData.SampleRestPositions = PointsSampler.SamplePositions;
			OutData.InterpolationWeights = InterpolationWeights.InverseEntries;
		}

		// From GroomRBFDeformer
		static void UpdateMeshSamples(const TArray<FVector3f>& TargetPositions, const FRBFInterpolation::FInterpolationData& InterpolationData, TArray<FVector3f>& OutSampleDeformations)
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
		static void ApplyRBFDeformation(const FRBFInterpolation::FInterpolationData& InterpolationData, const TArray<FVector3f>& SampleDeformations, UE::Geometry::FDynamicMesh3& DeformingMesh)
		{
			const uint32 SampleCount = InterpolationData.SampleRestPositions.Num();
			check(SampleCount + 4 == SampleDeformations.Num());
			for (const int32 VertexIndex : DeformingMesh.VertexIndicesItr())
			{
				const FVector3f RestControlPoint(FVector3f(DeformingMesh.GetVertexRef(VertexIndex)));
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

				DeformingMesh.SetVertex(VertexIndex, FVector3d(ControlPoint));
			}
		}		
	}

	void FRBFInterpolation::GenerateWeights(const UE::Geometry::FDynamicMesh3& BaseMesh, int32 NumInterpolationPoints, FInterpolationData& OutData)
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

	void FRBFInterpolation::DeformPoints(const TArray<FVector3f>& TargetPositions, const FInterpolationData& InterpolationData, UE::Geometry::FDynamicMesh3& DeformingMesh)
	{
		TArray<FVector3f> SampleDeformations;
		Private::UpdateMeshSamples(TargetPositions, InterpolationData, SampleDeformations);
		Private::ApplyRBFDeformation(InterpolationData, SampleDeformations, DeformingMesh);
	}
}