// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVHormoneDistributionHelper.h"

void PV::HormoneDistributionHelper::ComputeHormoneBasedAttachmentPoints(
	const FManagedArrayCollection& OutCollection,
	const DistributionConditionUtils::FNormalizedPointCaches& NormalizedPointCaches,
	const FHormoneSettings::FDistributionSettings& DistributionSettings,
	const FHormoneSettings::FScaleSettings& ScaleSettings,
	const FHormoneSettings::FVectorSettings& VectorSettings,
	const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
	FRandomStream& RandomStream, TArray<DistributionHelper::FAttachmentPoint>& OutAttachmentPoints)
{
	auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(OutCollection);
	auto BudDirectionAttribute = PV::FBudDirectionAttribute::GetAttribute(OutCollection);
	auto BranchGradientsAttribute = PV::FPointBranchGradientAttribute::GetAttribute(OutCollection);
	auto BudHormoneLevels = PV::FBudHormoneLevelsAttribute::GetAttribute(OutCollection);
	auto PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::GetAttribute(OutCollection);
	auto PointScaleAttribute = PV::FPointScaleAttribute::GetAttribute(OutCollection);
	auto PointPositionAttribute = PV::FPointPositionAttribute::GetAttribute(OutCollection);

	const int32 NumBranches = BranchPointsAttribute.Num();

	float PhyllotaxyFormationLeaf = 180;
	float MinBudsLeaf = 1;
	float MaxBudsLeaf = 1;
	bool ResetPhyllotaxyLeaf = PhyllotaxySettings.ResetPhyllotaxy;
	float PhyllotaxyOffsetLeaf = PhyllotaxySettings.PhyllotaxyOffset;

	switch (PhyllotaxySettings.PhyllotaxyType)
	{
	case EPhyllotaxyType::Alternate: PhyllotaxyFormationLeaf = 180 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 1;
		break;
	case EPhyllotaxyType::Opposite: PhyllotaxyFormationLeaf = PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 2;
		break;
	case EPhyllotaxyType::Decussate: PhyllotaxyFormationLeaf = 90 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 2;
		break;
	case EPhyllotaxyType::Whorled: PhyllotaxyFormationLeaf = 90 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = PhyllotaxySettings.MinimumNodeBuds;
		MaxBudsLeaf = PhyllotaxySettings.MaximumNodeBuds;
		break;
	case EPhyllotaxyType::Spiral:
		{
			// These leaf arrangement configurations where Distichous is two leaves, Tristichous is three etc.
			switch (PhyllotaxySettings.PhyllotaxyFormation)
			{
			case EPhyllotaxyFormation::Distichous: PhyllotaxyFormationLeaf = 180 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Tristichous: PhyllotaxyFormationLeaf = 120 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Pentastichous: PhyllotaxyFormationLeaf = 144 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Octastichous: PhyllotaxyFormationLeaf = 135 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Parastichous: PhyllotaxyFormationLeaf = PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			}

			MinBudsLeaf = MaxBudsLeaf = 1;
			break;
		}
	}

	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

		if (BranchPoints.Num() < 2) continue;

		const float FirstPointLengthFromRoot = PointLengthFromRootAttribute[BranchPoints[0]];
		const float LastPointLengthFromRoot = PointLengthFromRootAttribute[BranchPoints.Last()];
		const float BranchLength = LastPointLengthFromRoot - FirstPointLengthFromRoot;

		if (BranchLength <= KINDA_SMALL_NUMBER) continue;

		// Calculate Normalized Attachment Lookups
		TArray<float> NormalizedAttachmentPoints;
		float Increment = DistributionSettings.InstanceSpacing / BranchLength;
		const float AdjustedMaxPerBranch = DistributionSettings.MaxPerBranch == -1
			? BranchPoints.Num()
			: DistributionSettings.MaxPerBranch;
		float LookUp = 0.0f;

		for (int32 i = 0; i < AdjustedMaxPerBranch; ++i)
		{
			if (LookUp > 1.0f) break;

			float InstanceSpacingRampValue = DistributionSettings.InstanceSpacingRamp
				? DistributionSettings.InstanceSpacingRamp->GetRichCurveConst()->Eval(1.0f - LookUp)
				: Increment;

			// The increment is nudged slightly before blending with the weighted ramp value, the number is chosen based on observation
			float AdjustedIncrement = Increment + (InstanceSpacingRampValue * (Increment * 10.0f));
			AdjustedIncrement = FMath::Lerp(Increment, AdjustedIncrement, DistributionSettings.InstanceSpacingRampEffect);

			NormalizedAttachmentPoints.Add(1.0f - LookUp);
			LookUp += AdjustedIncrement;
		}

		// Compute Position, Angles, Scale and LengthFromRoot for attachment points

		// Compute based on first point attributes
		const FVector3f InitialApicalDirection(BudDirectionAttribute[BranchPoints[0]].Apical);
		FVector3f InitialAxillaryDirection(BudDirectionAttribute[BranchPoints[0]].Axillary);
		const FVector3f InitialUpVector(BudDirectionAttribute[BranchPoints[0]].UpVector);

		if (ResetPhyllotaxyLeaf)
		{
			InitialAxillaryDirection = FVector3f::CrossProduct(InitialApicalDirection, InitialUpVector);
		}

		if (PhyllotaxyOffsetLeaf > 0.01f)
		{
			const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), FMath::DegreesToRadians(PhyllotaxyOffsetLeaf));
			InitialAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection);
		}

		int32 AxillaryRotationIteration = 0;

		for (int32 Idx = 0; Idx < NormalizedAttachmentPoints.Num(); ++Idx)
		{
			for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num() - 1; ++BranchPointIndex)
			{
				const int32 CurrentPointIndex = BranchPoints[BranchPointIndex];
				const int32 NextPointIndex = BranchPoints[BranchPointIndex + 1];

				const float CurrentPointLengthFromRoot = PointLengthFromRootAttribute[CurrentPointIndex];
				const float NextPointLengthFromRoot = PointLengthFromRootAttribute[NextPointIndex];

				const float CurrentPointLfrNormalized = FMath::GetMappedRangeValueClamped(
					FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot), FVector2f(0.0f, 1.0f), CurrentPointLengthFromRoot);
				const float NextPointLfrNormalized = FMath::GetMappedRangeValueClamped(
					FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot), FVector2f(0.0f, 1.0f), NextPointLengthFromRoot);

				if (NormalizedAttachmentPoints[Idx] >= CurrentPointLfrNormalized && NormalizedAttachmentPoints[Idx] <= NextPointLfrNormalized)
				{
					const float DistanceAlpha = (NextPointLfrNormalized - CurrentPointLfrNormalized) < KINDA_SMALL_NUMBER
						? 1.0f
						: (NormalizedAttachmentPoints[Idx] - CurrentPointLfrNormalized) / (NextPointLfrNormalized - CurrentPointLfrNormalized);

					const float EthyleneLevel = FMath::Lerp(BudHormoneLevels[CurrentPointIndex].Ethylene, BudHormoneLevels[NextPointIndex].Ethylene,
						DistanceAlpha);

					if ((EthyleneLevel - 0.001f) >= DistributionSettings.EthyleneThreshold) continue;

					// Shared Properties for this segment
					const FVector3f Position = FMath::Lerp(PointPositionAttribute[CurrentPointIndex], PointPositionAttribute[NextPointIndex],
						DistanceAlpha);
					const float AttachmentPointLfr = FMath::GetMappedRangeValueClamped(
						FVector2f(0.0f, 1.0f), FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot), NormalizedAttachmentPoints[Idx]);

					// Scale Calculation
					const float CurrentPointBranchGradient = BranchGradientsAttribute[CurrentPointIndex];
					const float NextPointBranchGradient = BranchGradientsAttribute[NextPointIndex];
					const float BranchGradient = FMath::Clamp(FMath::Lerp(CurrentPointBranchGradient, NextPointBranchGradient, DistanceAlpha), 0.0f,
						1.0f);
					float BranchGradientRampValue = ScaleSettings.ScaleRamp
						? ScaleSettings.ScaleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient)
						: 1.0f;

					const float BranchScale = FMath::Lerp(PointScaleAttribute[CurrentPointIndex], PointScaleAttribute[NextPointIndex], DistanceAlpha);
					const float BranchScaledValue = BranchGradientRampValue * (BranchScale + 0.1f);
					BranchGradientRampValue = FMath::Clamp(FMath::Lerp(BranchGradientRampValue, BranchScaledValue, ScaleSettings.BranchScaleImpact),
						0.0f, 1.0f);

					float Scale = FMath::GetMappedRangeValueClamped(FVector2f(0.0f, 1.0f), FVector2f(ScaleSettings.MinScale, ScaleSettings.MaxScale),
						BranchGradientRampValue) * ScaleSettings.BaseScale;
					Scale *= RandomStream.FRandRange(ScaleSettings.RandomScaleMin, ScaleSettings.RandomScaleMax);

					// Conditions
					const FVector3f BudApicalDirectionVector = FMath::Lerp(BudDirectionAttribute[CurrentPointIndex].Apical,
						BudDirectionAttribute[NextPointIndex].Apical, DistanceAlpha);

					DistributionConditionUtils::ConditionPicker::FPointConditionSample ConditionSample;
					ConditionSample.UpAlignment = DistributionConditionUtils::UpAlignmentNormalized(BudApicalDirectionVector);
					ConditionSample.Light = FMath::Lerp(NormalizedPointCaches.Light[CurrentPointIndex], NormalizedPointCaches.Light[NextPointIndex],
						DistanceAlpha);
					ConditionSample.Health = FMath::Lerp(NormalizedPointCaches.Health[CurrentPointIndex],
						NormalizedPointCaches.Health[NextPointIndex], DistanceAlpha);
					ConditionSample.Scale = FMath::Lerp(NormalizedPointCaches.PScales[CurrentPointIndex],
						NormalizedPointCaches.PScales[NextPointIndex], DistanceAlpha);

					const bool bIsTip = (BranchPointIndex == BranchPoints.Num() - 2) && FMath::IsNearlyEqual(DistanceAlpha, 1.0f, 1e-3f);
					ConditionSample.Tip = DistributionConditionUtils::Tip(bIsTip);

					// Tip detection logic shared by Grafter
					bool bIsTipInstance = Idx == 0 && FMath::IsNearlyEqual(AttachmentPointLfr, LastPointLengthFromRoot, 0.001f);
					int32 TipPointIndex = bIsTipInstance
						? NextPointIndex
						: INDEX_NONE;

					// Determine Rotation / Multi-Buds
					int32 NumBuds = 1;
					TArray<FVector3f> ComputedUpVectors;
					TArray<FVector3f> ComputedNormalVectors;

					const FVector3f BudLightOptimalVector = FMath::Lerp(BudDirectionAttribute[CurrentPointIndex].LightOptimal,
						BudDirectionAttribute[NextPointIndex].LightOptimal, DistanceAlpha);
					const FQuat4f QuatRotation = FQuat4f::FindBetweenNormals(BudApicalDirectionVector.GetSafeNormal(),
						BudLightOptimalVector.GetSafeNormal());
					const FVector3f BaseNormalVector = QuatRotation.RotateVector(BudApicalDirectionVector);

					if (Idx == 0)
					{
						ComputedUpVectors.Add(BudApicalDirectionVector);
						ComputedNormalVectors.Add(BaseNormalVector);
					}
					else [[likely]]
					{
						float AxillaryRotationDegree = FMath::DegreesToRadians(PhyllotaxyFormationLeaf * AxillaryRotationIteration);
						const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), AxillaryRotationDegree);
						FVector3f NewAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection.GetSafeNormal());
						FQuat4f ApicalCorrection = FQuat4f::FindBetweenNormals(InitialApicalDirection.GetSafeNormal(),
							BudApicalDirectionVector.GetSafeNormal());
						NewAxillaryDirection = ApicalCorrection.RotateVector(NewAxillaryDirection).GetSafeNormal();

						NumBuds = RandomStream.RandRange(MinBudsLeaf, MaxBudsLeaf);
						float RotationPerBud = 360.0f / static_cast<float>(NumBuds);

						for (int32 i = 0; i < NumBuds; ++i)
						{
							float RotationAngle = FMath::DegreesToRadians(RotationPerBud * i);
							const FQuat4f AxillaryRotation(InitialApicalDirection.GetSafeNormal(), RotationAngle);
							FVector3f AxillaryDirectionModified = AxillaryRotation.RotateVector(NewAxillaryDirection.GetSafeNormal());

							if (VectorSettings.OverrideAxilAngle)
							{
								float AxilAngleRampValue = VectorSettings.AxilAngleRamp
									? FMath::Clamp(VectorSettings.AxilAngleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient), 0.0f, 1.0f)
									: 1.0f;
								AxilAngleRampValue *= VectorSettings.AxilAngleRampUpperValue;
								const float AxilAngleBlended = FMath::Lerp(VectorSettings.AxilAngle, AxilAngleRampValue,
									VectorSettings.AxilAngleRampEffect);

								const FVector3f RotationAxis = FVector3f::CrossProduct(BudApicalDirectionVector.GetSafeNormal(),
									AxillaryDirectionModified.GetSafeNormal());
								const FQuat4f Rotation(RotationAxis.GetSafeNormal(), FMath::DegreesToRadians(AxilAngleBlended));
								ComputedUpVectors.Add(Rotation.RotateVector(BudApicalDirectionVector.GetSafeNormal()));
							}
							else
							{
								ComputedUpVectors.Add(AxillaryDirectionModified);
							}
							ComputedNormalVectors.Add(BaseNormalVector);
						}
						AxillaryRotationIteration++;
					}

					// Create FAttachmentPoint for each generated bud
					for (int32 BudIdx = 0; BudIdx < NumBuds; ++BudIdx)
					{
						DistributionHelper::FAttachmentPoint Point;
						Point.BranchIndex = BranchIndex;
						Point.PointIndexA = CurrentPointIndex;
						Point.PointIndexB = NextPointIndex;
						Point.PointAlpha = DistanceAlpha;
						Point.Position = Position;
						Point.UpDirection = ComputedUpVectors[BudIdx];
						Point.NormalDirection = ComputedNormalVectors[BudIdx];
						Point.Scale = Scale;
						Point.LengthFromRoot = AttachmentPointLfr;
						Point.bIsTipInstance = bIsTipInstance;
						Point.TipPointIndex = TipPointIndex;
						Point.ConditionSample = ConditionSample;

						OutAttachmentPoints.Add(Point);
					}
				}
			}
		}
	}
}
