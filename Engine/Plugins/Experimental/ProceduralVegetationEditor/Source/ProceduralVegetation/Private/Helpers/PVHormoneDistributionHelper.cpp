// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVHormoneDistributionHelper.h"
#include "Helpers/PVAttributesHelper.h"

void PV::HormoneDistributionHelper::ComputeHormoneBasedAttachmentPoints(
	FManagedArrayCollection& OutCollection,
	const DistributionConditionUtils::FNormalizedPointCaches& NormalizedPointCaches,
	const FHormoneSettings::FDistributionSettings& DistributionSettings,
	const FHormoneSettings::FScaleSettings& ScaleSettings,
	const FHormoneSettings::FAxilSettings& AxilSettings,
	const FHormoneSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FPVFoliageDistributionVectorSettings& VectorSettings,
	FRandomStream& RandomStream, TArray<DistributionHelper::FAttachmentPoint>& OutAttachmentPoints)
{
	auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(OutCollection);
	auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(OutCollection);
	auto BudDirectionAttribute = PV::FBudDirectionAttribute::GetAttribute(OutCollection);
	auto BudHormoneLevels = PV::FBudHormoneLevelsAttribute::GetAttribute(OutCollection);
	auto PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::GetAttribute(OutCollection);
	auto PointScaleAttribute = PV::FPointScaleAttribute::GetAttribute(OutCollection);
	auto PointPositionAttribute = PV::FPointPositionAttribute::GetAttribute(OutCollection);
	auto BranchChildrenAttribute = FBranchChildrenAttribute::GetAttribute(OutCollection);
	auto BranchNumberAttribute = FBranchNumberAttribute::GetAttribute(OutCollection);
	
	if (!ValidateAttributeCollection(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BudDirectionAttribute,
		BudHormoneLevels,
		PointLengthFromRootAttribute,
		PointScaleAttribute,
		PointPositionAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute
	))
	{
		return;
	}

	auto PointPlantGradientAttribute = FPointPlantGradientAttribute::AddAttribute(OutCollection);
	AttributesHelper::ComputePointPlantGradient(
		{
			PointPlantGradientAttribute,
			BranchPointsAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchChildrenAttribute
		});
	
	const int32 NumBranches = BranchPointsAttribute.Num();

	const auto [
			PhyllotaxyFormationLeaf,
			MinBudsLeaf,
			MaxBudsLeaf,
			bResetPhyllotaxyLeaf,
			PhyllotaxyOffsetLeaf] =
		PhyllotaxySettingsHelper::ResolvePhyllotaxy(PhyllotaxySettings);

	int32 FoliageInstanceIndex = 0;
	
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

		if (BranchPoints.Num() < 2) continue;

#if DO_ENSURE
		for (int32 i = 0; i < BranchPoints.Num() - 1; ++i)
		{
			ensureMsgf(PointLengthFromRootAttribute[BranchPoints[i]] <= PointLengthFromRootAttribute[BranchPoints[i + 1]],
				TEXT("BranchPoints are not ordered root-to-tip at index %d for BranchIndex %d"), i, BranchIndex);
		}
#endif

		const float FirstPointLengthFromRoot = PointLengthFromRootAttribute[BranchPoints[0]];
		const float LastPointLengthFromRoot = PointLengthFromRootAttribute[BranchPoints.Last()];
		const float BranchLength = LastPointLengthFromRoot - FirstPointLengthFromRoot;

		if (BranchLength <= KINDA_SMALL_NUMBER) continue;

		// TODO: Fix this when enabling BranchGradientNormalized
		// const FVector2f BranchGradientRange = PV::AttributesHelper::GetBranchGradientRange(PointLengthFromRootAttribute, BranchPointsAttribute, BranchIndex);

		// Precompute resolved bud directions for each branch point
		TArray<TArray<FVector3f>> BranchBudDirPerPoint;
		
		BranchBudDirPerPoint.Reserve(BranchPoints.Num());
		
		for (int32 i = 0; i < BranchPoints.Num(); ++i)
		{
			BranchBudDirPerPoint.Add(AttributesHelper::GetBudDirection(
				BudDirectionAttribute, BranchPointsAttribute, BranchParentNumberAttribute,
				PointPositionAttribute, BranchIndex, i));
		}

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
		const FBudDirectionConstView InitialBudDirection(BranchBudDirPerPoint[0]);
		
		const FVector3f InitialApicalDirection(InitialBudDirection.Apical);
		FVector3f InitialAxillaryDirection(InitialBudDirection.Axillary);
		const FVector3f InitialUpVector(InitialBudDirection.UpVector);

		if (bResetPhyllotaxyLeaf)
		{
			InitialAxillaryDirection = FVector3f::CrossProduct(InitialApicalDirection, InitialUpVector);
		}

		if (PhyllotaxyOffsetLeaf > 0.01f)
		{
			const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), FMath::DegreesToRadians(PhyllotaxyOffsetLeaf));
			InitialAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection);
		}

		int32 AxillaryRotationIteration = 0;

		// Tip to Root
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
					const float CurrentPointBranchGradient = PV::AttributesHelper::GetBranchPointBranchGradient(PointLengthFromRootAttribute, BranchPointsAttribute, BranchIndex, BranchPointIndex);
					const float NextPointBranchGradient = PV::AttributesHelper::GetBranchPointBranchGradient(PointLengthFromRootAttribute, BranchPointsAttribute, BranchIndex, BranchPointIndex + 1);
					const float BranchGradient = FMath::Clamp(FMath::Lerp(CurrentPointBranchGradient, NextPointBranchGradient, DistanceAlpha), 0.0f, 1.0f);
					float BranchGradientRampValue = ScaleSettings.ScaleRamp
						? ScaleSettings.ScaleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient)
						: 1.0f;

					const float CurrentScale = PV::AttributesHelper::GetBranchPointScale(PointScaleAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, BranchPointIndex);
					const float NextScale = PV::AttributesHelper::GetBranchPointScale(PointScaleAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, BranchPointIndex + 1);
					const float BranchScale = FMath::Lerp(CurrentScale, NextScale, DistanceAlpha);
					const float BranchScaledValue = BranchGradientRampValue * (BranchScale + 0.1f);
					
					BranchGradientRampValue = FMath::Clamp(FMath::Lerp(BranchGradientRampValue, BranchScaledValue, ScaleSettings.BranchScaleImpact),
						0.0f, 1.0f);

					float Scale = FMath::GetMappedRangeValueClamped(FVector2f(0.0f, 1.0f), FVector2f(ScaleSettings.MinScale, ScaleSettings.MaxScale),
						BranchGradientRampValue) * ScaleSettings.BaseScale;
					Scale *= RandomStream.FRandRange(ScaleSettings.RandomScaleMin, ScaleSettings.RandomScaleMax);
					
					// Plant gradient
					const float CurrentPlantGradient = 1 - PointPlantGradientAttribute[CurrentPointIndex];
					const float NextPlantGradient = 1 - PointPlantGradientAttribute[NextPointIndex];
					const float PlantGradient = FMath::Lerp(CurrentPlantGradient, NextPlantGradient, DistanceAlpha);
					
					// Conditions
					const FBudDirectionConstView CurrentBudDir(BranchBudDirPerPoint[BranchPointIndex]);
					const FBudDirectionConstView NextBudDir(BranchBudDirPerPoint[BranchPointIndex + 1]);
					const FVector3f BudApicalDirectionVector = FMath::Lerp(CurrentBudDir.Apical, NextBudDir.Apical, DistanceAlpha);
					
					const FVector3f BudUpVector = FMath::Lerp(CurrentBudDir.UpVector, NextBudDir.UpVector, DistanceAlpha);
					
					const bool bIsTip = (BranchPointIndex == BranchPoints.Num() - 2) && FMath::IsNearlyEqual(DistanceAlpha, 1.0f, 1e-3f);

					DistributionConditionUtils::ConditionPicker::FPointConditionSample ConditionSample;
					ConditionSample.UpAlignment = DistributionConditionUtils::UpAlignmentNormalized(BudApicalDirectionVector);
					ConditionSample.Light = FMath::Lerp(NormalizedPointCaches.Light[CurrentPointIndex], NormalizedPointCaches.Light[NextPointIndex], DistanceAlpha);
					ConditionSample.Health = FMath::Lerp(NormalizedPointCaches.Health[CurrentPointIndex],NormalizedPointCaches.Health[NextPointIndex], DistanceAlpha);
					ConditionSample.Scale = FMath::Lerp(NormalizedPointCaches.PScales[CurrentPointIndex], NormalizedPointCaches.PScales[NextPointIndex], DistanceAlpha);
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

					const FVector3f BudLightOptimalVector = FMath::Lerp(CurrentBudDir.LightOptimal, NextBudDir.LightOptimal, DistanceAlpha);
					const FVector3f BudLightSubOptimalVector = FMath::Lerp(CurrentBudDir.LightSubOptimal, NextBudDir.LightSubOptimal, DistanceAlpha);
					
					const FQuat4f QuatRotation = FQuat4f::FindBetweenNormals(BudApicalDirectionVector.GetSafeNormal(),
						BudLightOptimalVector.GetSafeNormal());
					const FVector3f BaseNormalVector = QuatRotation.RotateVector(BudApicalDirectionVector);

					FVector3f UpVector = BudApicalDirectionVector;
					FVector3f NormalVector = BaseNormalVector;
					
					float AxillaryRotationDegree = FMath::DegreesToRadians(PhyllotaxyFormationLeaf * AxillaryRotationIteration);
					const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), AxillaryRotationDegree);
					FVector3f NewAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection.GetSafeNormal());
					
					FQuat4f ApicalCorrection = FQuat4f::FindBetweenNormals(InitialApicalDirection.GetSafeNormal(),
						BudApicalDirectionVector.GetSafeNormal());
					
					NewAxillaryDirection = ApicalCorrection.RotateVector(NewAxillaryDirection).GetSafeNormal();

					NumBuds = bIsTipInstance ? 1 : RandomStream.RandRange(MinBudsLeaf, MaxBudsLeaf);
					float RotationPerBud = 360.0f / static_cast<float>(NumBuds);

					for (int32 i = 0; i < NumBuds; ++i)
					{
						float RotationAngle = FMath::DegreesToRadians(RotationPerBud * i);
						const FQuat4f AxillaryRotation(InitialApicalDirection.GetSafeNormal(), RotationAngle);
						
						// Reset vectors for each bud.
						UpVector = AxillaryRotation.RotateVector(NewAxillaryDirection.GetSafeNormal());
						NormalVector = BaseNormalVector;

						if (AxilSettings.OverrideAxilAngle)
						{
							float AxilAngleRampValue = AxilSettings.AxilAngleRamp
								? FMath::Clamp(AxilSettings.AxilAngleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient), 0.0f, 1.0f)
								: 1.0f;
							
							AxilAngleRampValue *= AxilSettings.AxilAngleRampUpperValue;
							
							const float AxilAngleBlended = FMath::Lerp(AxilSettings.AxilAngle, AxilAngleRampValue,
								AxilSettings.AxilAngleRampEffect);

							const FVector3f RotationAxis = FVector3f::CrossProduct(BudApicalDirectionVector.GetSafeNormal(),
								UpVector.GetSafeNormal());
							
							const FQuat4f Rotation(RotationAxis.GetSafeNormal(), FMath::DegreesToRadians(AxilAngleBlended));
							UpVector = Rotation.RotateVector(BudApicalDirectionVector.GetSafeNormal()); 
						}
						
						// Call UpdateVectors here 
						DistributionVectorUtils::FPointVectorData PointVectorData;
						PointVectorData.ApicalDirection = BudApicalDirectionVector;
						PointVectorData.UpVector = BudUpVector;
						PointVectorData.bIsTip = bIsTipInstance;
						PointVectorData.LightOptimal = BudLightOptimalVector;
						PointVectorData.LightSubOptimal = BudLightSubOptimalVector;
						PointVectorData.BranchGradient = BranchGradient; 
						PointVectorData.BranchGradientNormalized = 0; //FMath::GetMappedRangeValueClamped(BranchGradientRange, FVector2f(0.f, 1.f), BranchGradient); // TODO: Enable this after fixing BranchGradientNormalized
						PointVectorData.PlantGradient = PlantGradient;
						
						DistributionVectorUtils::ApplyVectorSettings(VectorSettings, PointVectorData, FoliageInstanceIndex, UpVector, NormalVector);
						
						ComputedUpVectors.Add(UpVector);
						ComputedNormalVectors.Add(NormalVector);
						
						++FoliageInstanceIndex;
					}
					AxillaryRotationIteration++;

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
