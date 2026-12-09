// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conformers/WrapConformerFarField.h"

#include "Chaos/Core.h"
#include "Chaos/ImplicitQRSVD.h"
#include "Math/Matrix.h"
#include "Math/UnrealMathUtility.h"

namespace UE::CharacterMeshConformer::Private
{
	FVector3f FWeightedRigidFit::TransformPosition(const FVector3f& InPosition) const
	{
		return FVector3f(Rotation.RotateVector(FVector(InPosition) - SourceCentroid) + TargetCentroid);
	}

	bool ComputeWeightedRigidFit(
		TConstArrayView<FVector3f> InSourcePoints,
		TConstArrayView<FVector3f> InTargetPoints,
		TConstArrayView<int32> InIndices,
		TConstArrayView<float> InWeights,
		FWeightedRigidFit& OutFit)
	{
		if (InIndices.Num() != InWeights.Num())
		{
			return false;
		}

		double TotalWeight = 0.0;
		int32 NumWeightedPoints = 0;
		FVector SourceCentroid = FVector::ZeroVector;
		FVector TargetCentroid = FVector::ZeroVector;
		for (int32 Index = 0; Index < InIndices.Num(); ++Index)
		{
			const int32 PointIndex = InIndices[Index];
			if (!InSourcePoints.IsValidIndex(PointIndex) || !InTargetPoints.IsValidIndex(PointIndex))
			{
				return false;
			}

			const double Weight = InWeights[Index];
			if (Weight <= 0.0)
			{
				continue;
			}

			TotalWeight += Weight;
			++NumWeightedPoints;
			SourceCentroid += Weight * FVector(InSourcePoints[PointIndex]);
			TargetCentroid += Weight * FVector(InTargetPoints[PointIndex]);
		}

		if (NumWeightedPoints < 3 || TotalWeight <= UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}

		SourceCentroid /= TotalWeight;
		TargetCentroid /= TotalWeight;

		// Covariance = sum of Weight * Target' * Source'^T; its closest rotation maps source offsets onto target offsets.
		Chaos::FMatrix33 CovarianceMatrix(0.0);
		for (int32 Index = 0; Index < InIndices.Num(); ++Index)
		{
			const double Weight = InWeights[Index];
			if (Weight <= 0.0)
			{
				continue;
			}

			const FVector SourceOffset = FVector(InSourcePoints[InIndices[Index]]) - SourceCentroid;
			const FVector TargetOffset = FVector(InTargetPoints[InIndices[Index]]) - TargetCentroid;
			CovarianceMatrix += Weight * Chaos::FMatrix33::OuterProduct(TargetOffset, SourceOffset);
		}

		// Singular values come sorted by decreasing magnitude. Collinear or coincident points have no significant second one,
		// which leaves the rotation about their line unconstrained and the one PolarDecomposition returns arbitrary. The
		// singular values grow with the squared spread of the points, so the ratio rejects sets narrower than ~1% of their length.
		Chaos::FMatrix33 SingularU;
		Chaos::FMatrix33 SingularV;
		Chaos::FVec3 Sigma;
		Chaos::SingularValueDecomposition(CovarianceMatrix, SingularU, Sigma, SingularV);
		if (Sigma[0] <= UE_DOUBLE_SMALL_NUMBER || FMath::Abs(Sigma[1]) < UE_KINDA_SMALL_NUMBER * Sigma[0])
		{
			return false;
		}

		Chaos::FMatrix33 RotationMatrix;
		Chaos::FMatrix33 Stretch;
		Chaos::PolarDecomposition(CovarianceMatrix, RotationMatrix, Stretch);

		// FMatrix transforms row vectors (V * M), so it needs the transpose of the column-vector rotation. PolarDecomposition's
		// result read through GetAt is already that transpose (covered by the RigidFit automation test).
		FMatrix UnrealRotation = FMatrix::Identity;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Column = 0; Column < 3; ++Column)
			{
				UnrealRotation.M[Row][Column] = RotationMatrix.GetAt(Row, Column);
			}
		}

		OutFit.Rotation = FQuat(UnrealRotation).GetNormalized();
		OutFit.SourceCentroid = SourceCentroid;
		OutFit.TargetCentroid = TargetCentroid;
		return true;
	}

	float ComputeWrapWeight(float InDistance, float InInnerDistance, float InOuterDistance)
	{
		return 1.0f - FMath::SmoothStep(InInnerDistance, InOuterDistance, InDistance);
	}
}
