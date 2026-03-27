// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVParametricDistributionHelper.h"

#include "PVAttributesHelper.h"
#include "Facades/PVBranchFacade.h"
#include "Helpers/PVUtilities.h"

float PV::ParametricDistributionHelper::IndexedRandom01(const int32 Seed)
{
	const FRandomStream LocalRandom(Seed);
	return LocalRandom.GetFraction();
}

float PV::ParametricDistributionHelper::IndexedRandomRange(const int32 Seed, const float MinValue, const float MaxValue)
{
	return FMath::Lerp(MinValue, MaxValue, IndexedRandom01(Seed));
}

int32 PV::ParametricDistributionHelper::IndexedRandomIntInclusive(const int32 Seed, const int32 MinValue, const int32 MaxValue)
{
	if (MinValue >= MaxValue)
	{
		return MinValue;
	}

	const FRandomStream LocalRandom(Seed);
	return LocalRandom.RandRange(MinValue, MaxValue);
}

float PV::ParametricDistributionHelper::ComputeAttachmentScale(
	const int32 BudIndex,
	const int32 RandomSeed,
	const float PlantGradient,
	const float BranchGradient,
	const float LengthRatio,
	const FParametricSettings::FScaleSettings& ScaleSettings, 
	const float RelativeStart, 
	const float RelativeEnd)
{
	float RampLookup =
		(ScaleSettings.ScaleRampBasis == FParametricSettings::EDistributionBasis::Branch)
		? BranchGradient
		: PlantGradient;

	RampLookup = FMath::GetMappedRangeValueClamped(
			FVector2f(RelativeStart, RelativeEnd),
			FVector2f(0.0f, 1.0f),
			RampLookup);
	float ScaleRampValue = ScaleSettings.ScaleRamp->GetRichCurveConst()->Eval(RampLookup);

	if (ScaleSettings.ScaleRampBasis == FParametricSettings::EDistributionBasis::Branch)
	{
		ScaleRampValue = FMath::GetMappedRangeValueClamped(
			FVector2f(0.0f, 1.0f),
			FVector2f(0.0f, LengthRatio),
			ScaleRampValue);
	}

	const float RandomScaleFactor = IndexedRandomRange(
		BudIndex + RandomSeed + 36,
		ScaleSettings.RandomizeScaleAngleMinimum,
		ScaleSettings.RandomizeScaleAngleMaximum);

	return ScaleRampValue * RandomScaleFactor * ScaleSettings.BaseScale;
}

void PV::ParametricDistributionHelper::ComputeAttachmentPoints(
	FManagedArrayCollection& OutCollection,
	const FNormalizedPointCaches& NormalizedPointCaches,
	const FParametricSettings::FSpacingSettings& SpacingSettings,
	const FParametricSettings::FPhyllotaxySettings& PhyllotaxySettings,
	const FParametricSettings::FAngleSettings& AngleSettings,
	const FParametricSettings::FScaleSettings& ScaleSettings,
	const int32 RandomSeed,
	TArray<DistributionHelper::FAttachmentPoint>& OutAttachmentPoints)
{
	auto BranchParentNumberAttribute = FBranchParentNumberAttribute::GetAttribute(OutCollection);
	auto BranchChildrenAttribute = FBranchChildrenAttribute::GetAttribute(OutCollection);
	auto BranchNumberAttribute = FBranchNumberAttribute::GetAttribute(OutCollection);
	auto BranchPointsAttribute = FBranchPointsAttribute::GetAttribute(OutCollection);
	auto PointPositionAttribute = FPointPositionAttribute::GetAttribute(OutCollection);
	auto BudDirectionAttribute = FBudDirectionAttribute::GetAttribute(OutCollection);
	auto PointLengthFromRootAttribute = FPointLengthFromRootAttribute::GetAttribute(OutCollection);

	if (!ValidateAttributeCollection(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute,
		PointPositionAttribute,
		BudDirectionAttribute,
		PointLengthFromRootAttribute
	))
	{
		return;
	}

	const int32 NumOfBranches = BranchPointsAttribute.Num();

	const auto [
			PhyllotaxyFormationLeaf,
			MinBudsLeaf,
			MaxBudsLeaf,
			bResetPhyllotaxyLeaf,
			PhyllotaxyOffsetLeaf] =
		PhyllotaxySettingsHelper::ResolvePhyllotaxy(PhyllotaxySettings);
	
	// Only need to do this temporarily since legacy skeleton has inconsistent data in children
	// TODO: Remove this once support for legacy skeletons is dropped
	PV::Facades::FBranchFacade BranchFacadeOut(OutCollection);
	BranchFacadeOut.RecomputeBranchChildren();
	BranchFacadeOut.RecomputeBranchParents();

	auto PointPlantGradientAttribute = FPointPlantGradientAttribute::AddAttribute(OutCollection);
	AttributesHelper::ComputePointPlantGradient(
		{
			PointPlantGradientAttribute,
			BranchPointsAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchChildrenAttribute
		});

	TMap<int32, float> BranchIndicesToBranchLengths = ComputeBranchLengths(PointLengthFromRootAttribute, BranchPointsAttribute);
	float MaxBranchLength = -1.0f;
	float AverageBranchLength = 0.0f;

	for (const auto IndexLengthPair : BranchIndicesToBranchLengths)
	{
		const float BranchLength = IndexLengthPair.Value;
		MaxBranchLength = FMath::Max(BranchLength, MaxBranchLength);
		AverageBranchLength = AverageBranchLength + BranchLength;
	}

	check(MaxBranchLength > KINDA_SMALL_NUMBER);
	if (MaxBranchLength < KINDA_SMALL_NUMBER)
	{
		return;
	}

	AverageBranchLength = AverageBranchLength / BranchIndicesToBranchLengths.Num();
	AverageBranchLength = FMath::Lerp(AverageBranchLength, MaxBranchLength, 0.33f);
	
	int32 GlobalBudIndex = 0;

	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		// Check generation limit
		const TArray<int32>& BranchParents = BranchFacadeOut.GetParents(BranchIndex);
		if (SpacingSettings.LimitStartGeneration && BranchParents.Num() < SpacingSettings.StartGeneration)
		{
			continue;
		}

		if (SpacingSettings.LimitEndGeneration && BranchParents.Num() > SpacingSettings.EndGeneration)
		{
			continue;
		}

		const float LengthRatio = BranchIndicesToBranchLengths[BranchIndex] / MaxBranchLength;
		int32 LoopNumber = SpacingSettings.BranchDensity;
		if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Branch)
		{
			LoopNumber = static_cast<int32>(LoopNumber * LengthRatio);
		}
		else if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Plant)
		{
			LoopNumber = static_cast<int32>(LoopNumber * (AverageBranchLength / MaxBranchLength));
		}

		LoopNumber = FMath::Max(LoopNumber, 1);

		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

		if (BranchPoints.Num() < 2)
		{
			continue;
		}

		TArray<int32> SortedPointIndices = BranchPoints;
		SortedPointIndices.Sort([PointLengthFromRootAttribute](const int32& A, const int32& B)
			{
				return PointLengthFromRootAttribute[A] < PointLengthFromRootAttribute[B];
			});

		const int32 FirstPointIndex = SortedPointIndices[0];
		const int32 TipPointIndex = SortedPointIndices.Last();
		const float PlantGradientAtRoot = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
		const float LFRofRoot = PointLengthFromRootAttribute[FirstPointIndex];
		const float LFRofTip = PointLengthFromRootAttribute[TipPointIndex];

		FVector3f PreviousAcceptedPosition = PointPositionAttribute[FirstPointIndex];

		const FVector3f InitialApicalDirection = BudDirectionAttribute[FirstPointIndex].Apical.GetSafeNormal();
		const FVector3f InitialUpVector = BudDirectionAttribute[FirstPointIndex].UpVector.GetSafeNormal();

		FVector3f InitialAxillaryDirection = BudDirectionAttribute[FirstPointIndex].UpVector.GetSafeNormal();
		if (bResetPhyllotaxyLeaf)
		{
			InitialAxillaryDirection = FVector3f::CrossProduct(InitialApicalDirection, InitialUpVector).GetSafeNormal();
		}

		if (InitialAxillaryDirection.IsNearlyZero())
		{
			FVector Axis1, Axis2;
			FVector(InitialApicalDirection).FindBestAxisVectors(Axis1, Axis2);
			InitialAxillaryDirection = FVector3f(Axis2);
		}

		if (FMath::Abs(PhyllotaxyOffsetLeaf) > KINDA_SMALL_NUMBER)
		{
			const FQuat4f OffsetQuat(InitialApicalDirection, FMath::DegreesToRadians(PhyllotaxyOffsetLeaf));
			InitialAxillaryDirection = OffsetQuat.RotateVector(InitialAxillaryDirection).GetSafeNormal();
		}

		int32 AxillaryRotationIteration = 0;

		for (int32 j = 0; j < LoopNumber; j++)
		{
			float BaseValue = static_cast<float>(j) / FMath::Max(LoopNumber - 1, 1);
			float PlantGradient = 0.0f;
			float BranchGradient = 0.0f;
			float AttachmentPointLengthFromRoot = 0.0f;
			FVector3f Pos(0.0f, 0.0f, 0.0f);
			int32 PointIndexA = INDEX_NONE;
			int32 PointIndexB = INDEX_NONE;
			float PointAlpha = 0.0f;

			if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Plant)
			{
				PlantGradient = BaseValue;
				PlantGradient = SpacingSettings.SpacingRamp->GetRichCurveConst()->Eval(PlantGradient);
				PlantGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(SpacingSettings.RelativeStart, SpacingSettings.RelativeEnd),
					PlantGradient);

				if (PlantGradient < PlantGradientAtRoot)
				{
					continue;
				}

				Pos = SampleVectorByFloat(
					PlantGradient,
					SortedPointIndices,
					PointPlantGradientAttribute,
					PointPositionAttribute);

				AttachmentPointLengthFromRoot = SampleFloatByFloat(
					PlantGradient,
					SortedPointIndices,
					PointPlantGradientAttribute,
					PointLengthFromRootAttribute);

				BranchGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(LFRofRoot, LFRofTip),
					FVector2f(0.0f, 1.0f),
					AttachmentPointLengthFromRoot);

				FindPointByNormalizedLengthFromRoot(
					BranchGradient,
					SortedPointIndices,
					PointLengthFromRootAttribute,
					LFRofRoot,
					LFRofTip,
					PointIndexA,
					PointIndexB,
					PointAlpha);
			}
			else // SpacingBasis is Branch
			{
				BranchGradient = SpacingSettings.SpacingRamp->GetRichCurveConst()->Eval(BaseValue);
				BranchGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(SpacingSettings.RelativeStart, SpacingSettings.RelativeEnd),
					BranchGradient);

				if (SpacingSettings.BranchDensity == 1)
				{
					BranchGradient = SpacingSettings.RelativeEnd;
					BaseValue = 1.0f;
				}

				if (!FindPointByNormalizedLengthFromRoot(
					BranchGradient,
					SortedPointIndices,
					PointLengthFromRootAttribute,
					LFRofRoot,
					LFRofTip,
					PointIndexA,
					PointIndexB,
					PointAlpha))
				{
					continue;
				}

				const FVector3f P0 = PointPositionAttribute[PointIndexA];
				const FVector3f P1 = PointPositionAttribute[PointIndexB];
				Pos = FMath::Lerp(P0, P1, PointAlpha);

				AttachmentPointLengthFromRoot = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(LFRofRoot, LFRofTip),
					BranchGradient);
			}

			if (PointIndexA == INDEX_NONE || PointIndexB == INDEX_NONE)
			{
				continue;
			}

			const float PlantGradient0 = 1.0f - PointPlantGradientAttribute[PointIndexA];
			const float PlantGradient1 = 1.0f - PointPlantGradientAttribute[PointIndexB];
			PlantGradient = FMath::Lerp(PlantGradient0, PlantGradient1, PointAlpha);

			const float PreviousDistance = FVector3f::Distance(Pos, PreviousAcceptedPosition);
			if (PreviousDistance < 0.001f)
			{
				continue;
			}
			PreviousAcceptedPosition = Pos;

			int32 NumBuds = IndexedRandomIntInclusive(
				BranchIndex + 256,
				MinBudsLeaf,
				MaxBudsLeaf);

			NumBuds = FMath::Max(NumBuds, 1);

			const bool bIsTipInstance =
				FMath::IsNearlyEqual(AttachmentPointLengthFromRoot, LFRofTip, 0.001f) &&
				(BranchGradient >= 0.999f || FMath::IsNearlyEqual(BranchGradient, SpacingSettings.RelativeEnd, 0.001f));
			
			if (j == 0 || bIsTipInstance)
			{
				NumBuds = 1;
			}

			const FVector3f BudDirectionApicalA = BudDirectionAttribute[PointIndexA].Apical;
			const FVector3f BudDirectionApicalB = BudDirectionAttribute[PointIndexB].Apical;
			const FVector3f BudDirectionUpA = BudDirectionAttribute[PointIndexA].UpVector;
			const FVector3f BudDirectionUpB = BudDirectionAttribute[PointIndexB].UpVector;

			const FVector3f ApicalDirection = FMath::Lerp(BudDirectionApicalA, BudDirectionApicalB, PointAlpha);
			const FVector3f BudDirectionUp = FMath::Lerp(BudDirectionUpA, BudDirectionUpB, PointAlpha);

			float SitePhaseDegrees = 0.0f;
			if (j > 0)
			{
				SitePhaseDegrees = PhyllotaxyFormationLeaf * static_cast<float>(AxillaryRotationIteration);
			}

			const FQuat4f SitePhaseQuat(InitialApicalDirection, FMath::DegreesToRadians(SitePhaseDegrees));
			FVector3f SiteAxillaryDirection = SitePhaseQuat.RotateVector(InitialAxillaryDirection).GetSafeNormal();

			const FQuat4f ApicalCorrection = FQuat4f::FindBetweenNormals(
				InitialApicalDirection,
				ApicalDirection.GetSafeNormal());

			SiteAxillaryDirection = ApicalCorrection.RotateVector(SiteAxillaryDirection).GetSafeNormal();

			for (int32 k = 0; k < NumBuds; ++k)
			{
				const float Scale = ComputeAttachmentScale(
					GlobalBudIndex,
					RandomSeed,
					PlantGradient,
					BranchGradient,
					LengthRatio,
					ScaleSettings, 
					SpacingSettings.RelativeStart, 
					SpacingSettings.RelativeEnd);

				FVector3f UpDirection;
				FVector3f NormalDirection;

				ComputeRotationAnglesForAttachment(
					ApicalDirection,
					BudDirectionUp,
					SiteAxillaryDirection,
					PlantGradient,
					BranchGradient,
					j,
					k,
					NumBuds,
					GlobalBudIndex,
					RandomSeed,
					AngleSettings,
					SpacingSettings,
					UpDirection,
					NormalDirection);

				if (bIsTipInstance)
				{
					const int32 SecondToLastPointIndex = SortedPointIndices[SortedPointIndices.Num() - 2];
					const FVector3f TipPosition = PointPositionAttribute[TipPointIndex];
					const FVector3f SecondToLastPointPosition = PointPositionAttribute[SecondToLastPointIndex];
					FVector3f TipTangent = (TipPosition - SecondToLastPointPosition).GetSafeNormal();

					if (TipTangent.IsNearlyZero())
					{
						TipTangent = ApicalDirection.GetSafeNormal();
					}

					const FVector3f OldUp = UpDirection.GetSafeNormal();
					FQuat4f AlignQuat = FQuat4f::FindBetweenNormals(OldUp, TipTangent);

					UpDirection = TipTangent;
					NormalDirection = AlignQuat.RotateVector(NormalDirection).GetSafeNormal();

					if (FMath::Abs(FVector3f::DotProduct(UpDirection, NormalDirection)) > 0.999f)
					{
						FVector Axis1, Axis2;
						FVector(UpDirection).FindBestAxisVectors(Axis1, Axis2);
						NormalDirection = FVector3f(Axis1);
					}
				}

				ConditionPicker::FPointConditionSample Sample;
				Sample.UpAlignment = UpAlignmentNormalized(ApicalDirection);
				Sample.Tip = Tip(bIsTipInstance);

				if (PointIndexA != INDEX_NONE && PointIndexB != INDEX_NONE)
				{
					Sample.Light = FMath::Lerp(NormalizedPointCaches.Light[PointIndexA], NormalizedPointCaches.Light[PointIndexB], PointAlpha);
					Sample.Health = FMath::Lerp(NormalizedPointCaches.Health[PointIndexA], NormalizedPointCaches.Health[PointIndexB], PointAlpha);
					Sample.Scale = FMath::Lerp(NormalizedPointCaches.PScales[PointIndexA], NormalizedPointCaches.PScales[PointIndexB], PointAlpha);
				}
				else
				{
					Sample.Light = 0.0f;
					Sample.Health = 0.0f;
					Sample.Scale = 0.0f;
				}

				OutAttachmentPoints.Add({
					.BranchIndex = BranchIndex,
					.PointIndexA = PointIndexA,
					.PointIndexB = PointIndexB,
					.PointAlpha = PointAlpha,
					.Position = Pos,
					.UpDirection = UpDirection,
					.NormalDirection = NormalDirection,
					.Scale = Scale,
					.LengthFromRoot = AttachmentPointLengthFromRoot,
					.bIsTipInstance = bIsTipInstance,
					.TipPointIndex = TipPointIndex,
					.ConditionSample = Sample
				});

				++GlobalBudIndex;
			}

			if (j > 0)
			{
				++AxillaryRotationIteration;
			}
		}
	}
}

TMap<int32, float> PV::ParametricDistributionHelper::ComputeBranchLengths(FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
                                                                          FBranchPointsAttributeConstView BranchPointsAttribute)
{
	const int32 NumOfBranches = BranchPointsAttribute.Num();
	TMap<int32, float> BranchIndicesToBranchLengths;
	BranchIndicesToBranchLengths.Reserve(NumOfBranches);

	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		if (BranchPoints.Num() < 2)
		{
			BranchIndicesToBranchLengths.Add(BranchIndex, 0.0f);
			continue;
		}

		TArray<int32> SortedPointIndices = BranchPoints;
		SortedPointIndices.Sort([PointLengthFromRootAttribute](const int32& A, const int32& B)
			{
				return PointLengthFromRootAttribute[A] < PointLengthFromRootAttribute[B];
			});

		const int32 RootPointIndex = SortedPointIndices[0];
		const int32 BranchTipPointIndex = SortedPointIndices.Last();

		const float RootPointLFR = PointLengthFromRootAttribute[RootPointIndex];
		const float TipPointLFR = PointLengthFromRootAttribute[BranchTipPointIndex];
		const float BranchLength = TipPointLFR - RootPointLFR;

		BranchIndicesToBranchLengths.Add(BranchIndex, BranchLength);
	}

	return BranchIndicesToBranchLengths;
}

FVector3f PV::ParametricDistributionHelper::SampleVectorByFloat(const float SampleValue, const TArray<int32>& SortedPointIndices,
                                                                FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
                                                                FPointPositionAttributeConstView PointPositionAttribute)
{
	if (SortedPointIndices.Num() < 2)
	{
		return FVector3f();
	}

	const int32 FirstPointIndex = SortedPointIndices[0];
	const int32 LastPointIndex = SortedPointIndices.Last();
	float Value0 = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
	float Value1 = 1.0f - PointPlantGradientAttribute[LastPointIndex];
	FVector3f OutValue(Value0, Value0, Value0);

	if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
	{
		for (int32 i = 1; i < SortedPointIndices.Num(); i++)
		{
			Value1 = 1.0f - PointPlantGradientAttribute[SortedPointIndices[i]];
			if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
			{
				FVector3f P0 = PointPositionAttribute[SortedPointIndices[i - 1]];
				FVector3f P1 = PointPositionAttribute[SortedPointIndices[i]];

				float Blend = FMath::GetMappedRangeValueClamped(
					FVector2f(Value0, Value1),
					FVector2f(0.0f, 1.0f),
					SampleValue);

				OutValue = FMath::Lerp(P0, P1, Blend);
			}

			Value0 = Value1;
		}
	}
	else
	{
		if (FMath::Abs(Value0 - SampleValue) > FMath::Abs(Value1 - SampleValue))
		{
			OutValue = FVector3f(Value1, Value1, Value1);
		}
	}

	return OutValue;
}

float PV::ParametricDistributionHelper::SampleFloatByFloat(const float SampleValue, const TArray<int32>& SortedPointIndices,
                                                           FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
                                                           FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute)
{
	if (SortedPointIndices.Num() < 2)
	{
		return -1.0f;
	}

	const int32 FirstPointIndex = SortedPointIndices[0];
	const int32 LastPointIndex = SortedPointIndices.Last();
	float Value0 = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
	float Value1 = 1.0f - PointPlantGradientAttribute[LastPointIndex];
	float OutValue = Value0;

	if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
	{
		for (int32 i = 1; i < SortedPointIndices.Num(); i++)
		{
			Value1 = 1.0f - PointPlantGradientAttribute[SortedPointIndices[i]];
			if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
			{
				float P0 = PointLengthFromRootAttribute[SortedPointIndices[i - 1]];
				float P1 = PointLengthFromRootAttribute[SortedPointIndices[i]];

				float Blend = FMath::GetMappedRangeValueClamped(
					FVector2f(Value0, Value1),
					FVector2f(0.0f, 1.0f),
					SampleValue);

				OutValue = FMath::Lerp(P0, P1, Blend);
			}

			Value0 = Value1;
		}
	}
	else
	{
		if (FMath::Abs(Value0 - SampleValue) > FMath::Abs(Value1 - SampleValue))
		{
			OutValue = Value1;
		}
	}

	return OutValue;
}

bool PV::ParametricDistributionHelper::FindPointByNormalizedLengthFromRoot(float SampleValue, const TArray<int32>& SortedPointIndices,
                                                                           FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
                                                                           const float LFRofRoot, const float LFRofTip, int32& PreviousPointIndex,
                                                                           int32& NextPointIndex, float& OutAlpha)
{
	if (SortedPointIndices.Num() < 2)
	{
		return false;
	}

	SampleValue = FMath::Clamp(SampleValue, 0.0f, 1.0f);

	const float SampleLengthFromRoot = FMath::GetMappedRangeValueClamped(
		FVector2f(0.0f, 1.0f),
		FVector2f(LFRofRoot, LFRofTip),
		SampleValue);

	for (int32 i = 0; i < SortedPointIndices.Num() - 1; ++i)
	{
		const int32 P = SortedPointIndices[i];
		const int32 N = SortedPointIndices[i + 1];
		const float LFR0 = PointLengthFromRootAttribute[P];
		const float LFR1 = PointLengthFromRootAttribute[N];

		if (FMath::IsWithinInclusive(SampleLengthFromRoot, LFR0, LFR1)
			|| FMath::IsWithinInclusive(SampleLengthFromRoot, LFR1, LFR0))
		{
			const float Denominator = (LFR1 - LFR0);
			OutAlpha = (FMath::Abs(Denominator) <= KINDA_SMALL_NUMBER)
				? 0.0f
				: ((SampleLengthFromRoot - LFR0) / Denominator);
			OutAlpha = FMath::Clamp(OutAlpha, 0.0f, 1.0f);
			PreviousPointIndex = P;
			NextPointIndex = N;

			return true;
		}
	}

	PreviousPointIndex = SortedPointIndices[0];
	NextPointIndex = SortedPointIndices.Last();
	OutAlpha = (SampleValue < 0.5f)
		? 0.0f
		: 1.0f;

	return true;
}

void PV::ParametricDistributionHelper::ComputeRotationAnglesForAttachment(
	const FVector3f& ApicalDirection,
	const FVector3f& BudDirectionUp,
	const FVector3f& BaseAxillaryDirection,
	const float PlantGradient,
	const float CurveU,
	const int32 Iteration,
	const int32 SubIteration,
	const int32 NumSubIterations,
	const int32 BudIndex,
	const int32 RandomSeed,
	const FParametricSettings::FAngleSettings& AngleSettings,
	const FParametricSettings::FSpacingSettings& SpacingSettings,
	FVector3f& OutUpDirection,
	FVector3f& OutNormalDirection)
{
	const FVector3f ApicalDirectionNormalized = ApicalDirection.GetSafeNormal();
	if (ApicalDirectionNormalized.IsNearlyZero())
	{
		OutUpDirection = FVector3f(1, 0, 0);
		OutNormalDirection = FVector3f(0, 0, 1);
		return;
	}

	FVector3f BudDirectionNormalized = BaseAxillaryDirection.GetSafeNormal();
	if (BudDirectionNormalized.IsNearlyZero())
	{
		BudDirectionNormalized = BudDirectionUp.GetSafeNormal();
	}

	if (BudDirectionNormalized.IsNearlyZero())
	{
		FVector Axis1, Axis2;
		FVector(ApicalDirectionNormalized).FindBestAxisVectors(Axis1, Axis2);
		BudDirectionNormalized = FVector3f(Axis2);
	}

	FVector3f AxilAxis = FVector3f::CrossProduct(BudDirectionNormalized, ApicalDirectionNormalized).GetSafeNormal();
	if (AxilAxis.IsNearlyZero())
	{
		FVector Axis1, Axis2;
		FVector(ApicalDirectionNormalized).FindBestAxisVectors(Axis1, Axis2);
		AxilAxis = FVector3f(Axis2);
	}

	float RotationDegrees = AngleSettings.Rotation * static_cast<float>(Iteration);
	if (NumSubIterations > 0)
	{
		RotationDegrees += (360.0f / static_cast<float>(NumSubIterations)) * static_cast<float>(SubIteration + 1);
	}

	float AxilRampLookup = CurveU;
	if (AngleSettings.AxilAngleRampBasis == FParametricSettings::EDistributionBasis::Plant)
	{
		AxilRampLookup = PlantGradient;
	}

	AxilRampLookup = FMath::GetMappedRangeValueClamped(
		FVector2f(SpacingSettings.RelativeStart, SpacingSettings.RelativeEnd),
		FVector2f(0.0f, 1.0f),
		AxilRampLookup);
	const float AxilRampValue = AngleSettings.AxilAngleRamp->GetRichCurveConst()->Eval(AxilRampLookup);

	float AxilAngleInDegrees = AngleSettings.AxilAngle * AxilRampValue;
	AxilAngleInDegrees += IndexedRandomRange(
		BudIndex + RandomSeed + 12,
		AngleSettings.RandomizeAxilAngleMinimum,
		AngleSettings.RandomizeAxilAngleMaximum);

	AxilAngleInDegrees = FMath::Clamp(AxilAngleInDegrees, -90.0f, 90.0f);

	const FQuat4f AxilQuat(AxilAxis, FMath::DegreesToRadians(AxilAngleInDegrees));
	const FVector3f AxilAdjusted = AxilQuat.RotateVector(BudDirectionNormalized);

	const FQuat4f TwistQuat(ApicalDirectionNormalized, FMath::DegreesToRadians(RotationDegrees));

	OutUpDirection = TwistQuat.RotateVector(AxilAdjusted).GetSafeNormal();
	OutNormalDirection = TwistQuat.RotateVector(AxilQuat.RotateVector(ApicalDirectionNormalized)).GetSafeNormal();
}
