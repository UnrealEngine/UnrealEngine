// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PVAttributesHelper.h"

void PV::AttributesHelper::ComputeBudNumbers(
	FPointBudNumberAttributeView PointBudNumberAttribute,
	FBranchSourceBudNumberAttributeView BranchSourceBudNumberAttribute,
	FBranchPointsAttributeConstView BranchPointsAttribute
)
{
	for (int32 PointIndex = 0; PointIndex < PointBudNumberAttribute.Num(); ++PointIndex)
	{
		PointBudNumberAttribute[PointIndex] = PointIndex + 1;
	}

	for (int32 BranchIndex = 0; BranchIndex < BranchSourceBudNumberAttribute.Num(); ++BranchIndex)
	{
		check(BranchPointsAttribute[BranchIndex].Num() > 1);
		const int32 BranchRootPointIndex = BranchPointsAttribute[BranchIndex][0];
		BranchSourceBudNumberAttribute[BranchIndex] = PointBudNumberAttribute[BranchRootPointIndex];
	}
}

void PV::AttributesHelper::ComputeNjordPixelIndex(
	PV::FPointNjordPixelIndexAttributeView PointNjordPixelIndexAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches<int32>(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		1, 
		[&](int32 BranchIndex, int32& NjordPixelIndex)->EForEachResult
		{
			const bool bIsTrunk = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE;
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
			for (int32 i = 0; i < BranchPoints.Num(); ++i)
			{
				if (bIsTrunk || i != 0)
				{
					PointNjordPixelIndexAttribute[BranchPoints[i]] = NjordPixelIndex;
					NjordPixelIndex += 1;
				}
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeLengthFromRoot(
	PV::FPointLengthFromRootAttributeView PointLengthFromRootAttribute,
	PV::FPointLengthFromSeedAttributeView PointLengthFromSeedAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches(BranchParentNumberAttribute, BranchChildrenAttribute, BranchNumberAttribute, [&](int32 BranchIndex)->EForEachResult
	{
		const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];
		check(CurrentBranchPoints.Num() > 0);

		const int32 FirstPointIndex = CurrentBranchPoints[0];
		const int32 ParentBranchIndex = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex);

		if (ParentBranchIndex == INDEX_NONE)
		{
			PointLengthFromRootAttribute[FirstPointIndex] = 0.f; // No parent, length to root is 0
			PointLengthFromSeedAttribute[FirstPointIndex] = 0.f;
		}
		else
		{
			const TArray<int32>& ParentBranchPoints = BranchPointsAttribute[ParentBranchIndex];
			check(ParentBranchPoints.Num() > 0);

			const FVector3f& FirstPoint = PointPositionAttribute[FirstPointIndex];

			int32 ClosestParentPointIndex = ParentBranchPoints[0];
			float ClosestParentPointDistSquared = (PointPositionAttribute[ClosestParentPointIndex] - FirstPoint).SizeSquared();

			for (int32 i = 1; i < ParentBranchPoints.Num(); ++i)
			{
				const int32 PointIndex = ParentBranchPoints[i];
				const FVector3f ParentPoint = PointPositionAttribute[PointIndex];

				const float DistSquared = (ParentPoint - FirstPoint).SizeSquared();
				if (DistSquared > ClosestParentPointDistSquared)
				{
					continue;
				}

				const FVector3f ParentBranchDirection = [&]()
				{
					if (i < ParentBranchPoints.Num() - 1)
					{
						const int32 NextPointIndex = ParentBranchPoints[i + 1];
						return (PointPositionAttribute[NextPointIndex] - PointPositionAttribute[PointIndex]).GetSafeNormal();
					}

					if (i > 0)
					{
						const int32 PrevPointIndex = ParentBranchPoints[i - 1];
						return (PointPositionAttribute[PointIndex] - PointPositionAttribute[PrevPointIndex]).GetSafeNormal();
					}

					return FVector3f::UpVector;
				}();

				const FVector3f ParentPointToFirstPointDirection = (FirstPoint - ParentPoint).GetSafeNormal();
				if (ParentPointToFirstPointDirection.Dot(ParentBranchDirection) > 0)
				{
					ClosestParentPointIndex = PointIndex;
					ClosestParentPointDistSquared = DistSquared;
				}
			}

			PointLengthFromRootAttribute[FirstPointIndex] = PointLengthFromRootAttribute[ClosestParentPointIndex] + (ClosestParentPointDistSquared > 0 ? FMath::Sqrt(ClosestParentPointDistSquared) : 0) * 0.01 /*cm->m*/;
			PointLengthFromSeedAttribute[FirstPointIndex] = PointLengthFromRootAttribute[FirstPointIndex];
		}

		for (int32 i = 1; i < CurrentBranchPoints.Num(); ++i)
		{
			const int32 PointIndex = CurrentBranchPoints[i];
			const int32 PrevPointIndex = CurrentBranchPoints[i - 1];

			const FVector3f& Position = PointPositionAttribute[PointIndex];
			const FVector3f& PrevPosition = PointPositionAttribute[PrevPointIndex];

			PointLengthFromRootAttribute[PointIndex] = PointLengthFromRootAttribute[PrevPointIndex] + (Position - PrevPosition).Size() * 0.01 /*cm->m*/;
			PointLengthFromSeedAttribute[PointIndex] = PointLengthFromRootAttribute[PointIndex];
		}

		return EForEachResult::Continue;
	});
}

void PV::AttributesHelper::ComputeBudDevelopment(
	PV::FBudDevelopmentAttributeView BudDevelopmentAttribute,
	PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchParentsAttributeConstView BranchParentsAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	int32 MaxBudAge = 0;
	for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
	{
		MaxBudAge = FMath::Max(MaxBudAge, BranchPointsAttribute[BranchIndex].Num());
	}

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)
		{
			const float Gradient = PointPlantGradientAttribute[PointIndex];
			const int32 BudAge = FMath::RoundToInt(FMath::GetMappedRangeValueClamped(FVector2f(0, 1), FVector2f(1, float(MaxBudAge)), Gradient));

			BudDevelopmentAttribute[PointIndex].BudAge = BudAge;
			BudDevelopmentAttribute[PointIndex].RelativeBudAge = BudAge;
			BudDevelopmentAttribute[PointIndex].Generation = BranchParentsAttribute[BranchIndex].Num() + 1;

			return EForEachResult::Continue;
		}
	);

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)
		{
			const bool bIsRootBranch = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE;
			const int32 RootPointIndex = bIsRootBranch ? BranchPointsAttribute[BranchIndex][0] : BranchPointsAttribute[BranchIndex][1];
			const int32 BranchAge = BudDevelopmentAttribute[RootPointIndex].BudAge;
			BudDevelopmentAttribute[PointIndex].BranchAge = BranchAge;

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeBudDirections(
	PV::FBudDirectionAttributeView BudDirectionAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkPlantPoints_FusedPoints<int32>(
		BranchChildrenAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute,
		INDEX_NONE,
		[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32& PrevPointIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

			const FVector3f Apical = [&]()->FVector3f
			{
				if (BranchPointIndex < BranchPoints.Num() - 1)
				{
					const int32 NextPointIndex = BranchPoints[BranchPointIndex + 1];
					return (PointPositionAttribute[NextPointIndex] - PointPositionAttribute[PointIndex]).GetSafeNormal();
				}
				else if (BranchPointIndex > 0)
				{
					const int32 PrevPointIndex = BranchPoints[BranchPointIndex - 1];
					return (PointPositionAttribute[PointIndex] - PointPositionAttribute[PrevPointIndex]).GetSafeNormal();
				}

				ensure(false); // We should never be able to get here unless we have a branch with only 1 point
				return FVector3f::UpVector;
			}();

			const FVector3f UpVector = FRotationMatrix44f::MakeFromZX(Apical, FVector3f::ForwardVector).ToQuat().GetRightVector() * -1;
			const FVector3f PrevAxillary = PrevPointIndex == INDEX_NONE ? FVector3f::ForwardVector : BudDirectionAttribute[PrevPointIndex].Axillary;
			const FVector3f Axillary = FQuat4f(Apical, FMath::DegreesToRadians(135.f)).RotateVector(PrevAxillary);

			BudDirectionAttribute[PointIndex].Apical = Apical;
			BudDirectionAttribute[PointIndex].Axillary = Axillary;
			BudDirectionAttribute[PointIndex].LightOptimal = Apical;
			BudDirectionAttribute[PointIndex].LightSubOptimal = Apical;
			BudDirectionAttribute[PointIndex].GuideCurve = Apical;
			BudDirectionAttribute[PointIndex].UpVector = UpVector;
			
			PrevPointIndex = PointIndex;

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeBudHormoneLevels(
	PV::FBudHormoneLevelsAttributeView BudHormoneLevelsAttribute,
	PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute
)
{
	using namespace PV::AttributesHelper;
		
	for (int32 PointIndex = 0; PointIndex < BudHormoneLevelsAttribute.Num(); PointIndex++)
	{
		const float Gradient = PointPlantGradientAttribute[PointIndex];
		const float InverseGradient = 1.f - Gradient;

		BudHormoneLevelsAttribute[PointIndex].Apical = FMath::GetMappedRangeValueClamped(FVector2f(0.75, 1.0), FVector2f(0, 1), InverseGradient);
		BudHormoneLevelsAttribute[PointIndex].Axillary = 0;
		BudHormoneLevelsAttribute[PointIndex].AxillaryInhibition = 0;
		BudHormoneLevelsAttribute[PointIndex].Radical = 0;
		BudHormoneLevelsAttribute[PointIndex].Ethylene = Gradient;
		BudHormoneLevelsAttribute[PointIndex].Cykininin = 0;
	}
}

void PV::AttributesHelper::ComputeGradients(
	PV::FPointGroundGradientAttributeView PointGroundGradientAttribute,
	PV::FPointScaleGradientAttributeView PointScaleGradientAttribute,
	PV::FPointPlantGradientAttributeView PointPlantGradientAttribute,
	PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FPointScaleAttributeConstView PointScaleAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	const float* MaxLengthFromRoot = Algo::MaxElement(PointLengthFromRootAttribute);
	const float* MaxPointScale = Algo::MaxElement(PointScaleAttribute);
	if (MaxLengthFromRoot == nullptr || MaxPointScale == nullptr || *MaxLengthFromRoot == 0 || *MaxPointScale == 0)
	{
		return;
	}

	for (int32 PointIndex = 0; PointIndex < PointGroundGradientAttribute.Num(); PointIndex++)
	{
		const float LengthFromRoot = PointLengthFromRootAttribute[PointIndex];
		const float LengthFromRootAlpha = LengthFromRoot / *MaxLengthFromRoot;
		PointGroundGradientAttribute[PointIndex] = 1.0 - LengthFromRootAlpha;

		const float PointScale = PointScaleAttribute[PointIndex];
		const float PointScaleAlpha = PointScale / *MaxPointScale;
		PointScaleGradientAttribute[PointIndex] = PointScaleAlpha;
	}

	// PlantGradient - A gradient from 1-0 where the tip of each branch is 0, and the base of each branch is whatever the gradient of the parent branch is at that point.
	// BranchGradient - A gradient from 1-0 where 1 = base of the branch and 0 = tip of the branch
	RecursiveWalkBranches(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
			check(BranchPoints.Num() > 1);

			const float BasePointPlantGradient = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE
				? 1.0
				: PointPlantGradientAttribute[BranchPoints[0]];

			for (int32 i = 0; i < BranchPoints.Num(); ++i)
			{
				const float BranchAlpha = i / float(BranchPoints.Num() - 1);
				const float PointPlantGradient = FMath::Lerp(BasePointPlantGradient, 0, BranchAlpha);
				PointPlantGradientAttribute[BranchPoints[i]] = PointPlantGradient;
				PointBranchGradientAttribute[BranchPoints[i]] = 1.0 - BranchAlpha;
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeBudStatus(
	PV::FBudStatusAttributeView BudStatusAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)->EForEachResult
		{
			PV::FBudStatusView BudStatusView = BudStatusAttribute[PointIndex];
			BudStatusView.ApicalMeristem = 0;
			BudStatusView.Codominant = 0;
			BudStatusView.Axillary = 0;
			BudStatusView.Seed = 0;
			BudStatusView.Dormant = 0;
			BudStatusView.Triggered = 1;
			BudStatusView.NumTriggered = 1;
			BudStatusView.Inactive = 1;
			BudStatusView.BrokenTip = 0;
			BudStatusView.Broken = 0;

			if (BranchPointsAttribute[BranchIndex].Last() == PointIndex) // IsTip
			{
				BudStatusView.ApicalMeristem = 1;
				BudStatusView.Dormant = 1;
				BudStatusView.Triggered = 0;
				BudStatusView.NumTriggered = 0;
				BudStatusView.Inactive = 0;
			}
			else if (BranchPointsAttribute[BranchIndex][0] == PointIndex) // Is branch root point.
				// Due to ForEachUniquePointOnBranches_FusedPoints only iterating shared points on the parent branch, we don't have to check whether this is the root branch
				// (as the root branch is the only branch which will have the root point iterated on by ForEachUniquePointOnBranches_FusedPoints).
			{
				BudStatusView.Seed = 1;
			}
			else
			{
				const int32 NumChildren = GetBranchPointChildBranchIndices_FusedPoints(
					BranchChildrenAttribute,
					BranchParentNumberAttribute,
					BranchNumberAttribute,
					BranchPointsAttribute,
					BranchIndex, 
					PointIndex
				).Num();

				if (NumChildren > 0) 
				{
					BudStatusView.NumTriggered = NumChildren;
					BudStatusView.Axillary = 1;
				}
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeBudLateralMeristem(
	PV::FBudLateralMeristemAttributeView BudLateralMeristemAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FPointScaleAttributeConstView PointScaleAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FBudDirectionAttributeConstView BudDirectionAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches_Reversed(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPointIndices = BranchPointsAttribute[BranchIndex];
			check(BranchPointIndices.Num() > 1);

			const FVector3f& FirstBranchPointPos = PointPositionAttribute[BranchPointIndices[0]];
			const FVector3f& SecondBranchPointPos = PointPositionAttribute[BranchPointIndices[1]];

			const FVector3f BranchDir = (SecondBranchPointPos - FirstBranchPointPos).GetSafeNormal();
			const FVector3f FirstPointNormal = BudDirectionAttribute[BranchPointIndices[0]].Apical;;
			
			const float ParentDot = FVector3f::DotProduct(BranchDir, FirstPointNormal);

			float PreviousPointDavinciValue = 0;
			for (int32 i = BranchPointIndices.Num() - 1; i>= 0; --i)
			{
				const int32 PointIndex = BranchPointIndices[i];
				const float ExisitingDavinciValue = BudLateralMeristemAttribute[PointIndex].Davinci;
				const float PointScale = PointScaleAttribute[PointIndex];
				const float AccumulatedDavinciValue = PreviousPointDavinciValue + ExisitingDavinciValue + PointScale;
				PreviousPointDavinciValue = AccumulatedDavinciValue;

				BudLateralMeristemAttribute[PointIndex].LateralMeristem = 0.0;
				BudLateralMeristemAttribute[PointIndex].Multiplier = 1;
				BudLateralMeristemAttribute[PointIndex].Inactive = 0.0;
				BudLateralMeristemAttribute[PointIndex].Davinci = AccumulatedDavinciValue;
				BudLateralMeristemAttribute[PointIndex].ParentDot = ParentDot;
				BudLateralMeristemAttribute[PointIndex].RootDistance = PointLengthFromRootAttribute[PointIndex];
				BudLateralMeristemAttribute[PointIndex].Degredation = 0.0;
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::AttributesHelper::ComputeBudLightDetected(PV::FBudLightDetectedAttributeView BudLightDetectedAttribute)
{
	for (int32 i = 0; i < BudLightDetectedAttribute.Num(); ++i)
	{
		BudLightDetectedAttribute[i].Availible = 1.0;
		BudLightDetectedAttribute[i].Resource = 1.0;
		BudLightDetectedAttribute[i].Branch = 1.0;
		BudLightDetectedAttribute[i].Collision = 0.0;
	}
}

void PV::AttributesHelper::InterpolatePointsScales(
	PV::FPointScaleAttributeView PointScaleAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

			float CurrentPointScale = PointScaleAttribute[BranchPoints.Last()];
			float CurrentLengthFromRoot = PointLengthFromRootAttribute[BranchPoints.Last()];

			for (int32 i = BranchPoints.Num() - 1; i >= 0; --i)
			{
				float NextValidScale = -1;
				float NextValidScale_LengthFromRoot = -1;
				int32 NextValidScale_Index = INDEX_NONE;

				for (int32 j = i - 1; j >= 0; --j)
				{
					const int32 PointIndex = BranchPoints[j];
					const float PointScale = PointScaleAttribute[PointIndex];
					if (PointScale > 0)
					{
						NextValidScale = PointScale;
						NextValidScale_LengthFromRoot = PointLengthFromRootAttribute[PointIndex];
						NextValidScale_Index = j;
						break;
					}
				}

				if (NextValidScale_Index == INDEX_NONE)
				{
					for (int32 j = i - 1; j >= 0; --j)
					{
						PointScaleAttribute[BranchPoints[j]] = CurrentPointScale;
					}
					break;
				}

				if (NextValidScale_Index == i - 1)
				{
					CurrentPointScale = PointScaleAttribute[BranchPoints[NextValidScale_Index]];
					continue;
				}

				for (int32 j = i - 1; j >= NextValidScale_Index; --j)
				{
					const int32 PointIndex = BranchPoints[j];
					const float PointLengthFromRoot = PointLengthFromRootAttribute[PointIndex];
					const float Alpha = FMath::GetMappedRangeValueClamped(FVector2D(CurrentLengthFromRoot, NextValidScale_LengthFromRoot), FVector2D(0, 1), PointLengthFromRoot);
					const float PointScale = FMath::Lerp(CurrentPointScale, NextValidScale, Alpha);
					PointScaleAttribute[PointIndex] = PointScale;
				}

				CurrentPointScale = NextValidScale;
				CurrentLengthFromRoot = NextValidScale_LengthFromRoot;
				i = NextValidScale_Index + 1;
			}

			return EForEachResult::Continue;
		}
	);
}

bool PV::AttributesHelper::SplitFusedPoints(FManagedArrayCollection& Collection)
{
	if (!Collection.HasGroup(PV::GroupNames::PointGroup) || !Collection.HasGroup(PV::GroupNames::BranchGroup))
	{
		return false;
	}

	auto BranchPointsAttribute = FBranchPointsAttribute::GetAttribute(Collection);
	auto BranchParentNumberAttribute = FBranchParentNumberAttribute::GetAttribute(Collection);

	auto PointPositionAttribute = FPointPositionAttribute::GetAttribute(Collection);
	auto LengthFromRootAttribute = FPointLengthFromRootAttribute::GetAttribute(Collection);
	auto LengthFromSeedAttribute = FPointLengthFromSeedAttribute::GetAttribute(Collection);
	auto PointScaleGradientAttribute = FPointScaleGradientAttribute::GetAttribute(Collection);
	auto PointHullGradientAttribute = FPointHullGradientAttribute::GetAttribute(Collection);
	auto PointMainTrunkGradientAttribute = FPointMainTrunkGradientAttribute::GetAttribute(Collection);
	auto GroundGradientAttribute = FPointGroundGradientAttribute::GetAttribute(Collection);
	auto PointScaleAttribute = FPointScaleAttribute::GetAttribute(Collection);
	auto BudDirectionAttribute = FBudDirectionAttribute::GetAttribute(Collection);
	auto BudStatusAttribute = FBudStatusAttribute::GetAttribute(Collection);
	auto BudLateralMeristemAttribute = FBudLateralMeristemAttribute::GetAttribute(Collection);
	auto PointBranchGradientAttribute = FPointBranchGradientAttribute::GetAttribute(Collection);
	auto BudHormoneLevelsAttribute = FBudHormoneLevelsAttribute::GetAttribute(Collection);
	auto PlantGradientAttribute = FPointPlantGradientAttribute::GetAttribute(Collection);
	auto BudNumberAttribute = FPointBudNumberAttribute::GetAttribute(Collection);
	auto NjordPixelIndexAttribute = FPointNjordPixelIndexAttribute::GetAttribute(Collection);
	auto BudLightDetectedAttribute = FBudLightDetectedAttribute::GetAttribute(Collection);
	auto BudDevelopmentAttribute = FBudDevelopmentAttribute::GetAttribute(Collection);

	const int32* MaxBudNumber = Algo::MaxElement(BudNumberAttribute);
	check(MaxBudNumber != nullptr);

	int32 NewBudNumber = *MaxBudNumber + 1;

	for (int32 i = 0; i < BranchPointsAttribute.Num(); ++i)
	{
		const int32 BranchIndex = i;
		if (BranchParentNumberAttribute[BranchIndex] == 0)
		{
			continue;
		}

		const int32 NumPoints = PointPositionAttribute.Num();
		Collection.Resize(NumPoints + 1, PV::GroupNames::PointGroup);

		TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		const int32 PrevPointIndex = BranchPoints[0];
		const int32 NewPointIndex = NumPoints;

		BranchPoints[0] = NewPointIndex;

		PointPositionAttribute[NewPointIndex] = PointPositionAttribute[PrevPointIndex];
		LengthFromRootAttribute[NewPointIndex] = LengthFromRootAttribute[PrevPointIndex];
		LengthFromSeedAttribute[NewPointIndex] = LengthFromSeedAttribute[PrevPointIndex];
		PointScaleGradientAttribute[NewPointIndex] = PointScaleGradientAttribute[PrevPointIndex];
		PointHullGradientAttribute[NewPointIndex] = PointHullGradientAttribute[PrevPointIndex];
		PointMainTrunkGradientAttribute[NewPointIndex] = PointMainTrunkGradientAttribute[PrevPointIndex];
		GroundGradientAttribute[NewPointIndex] = GroundGradientAttribute[PrevPointIndex];
		PointScaleAttribute[NewPointIndex] = PointScaleAttribute[PrevPointIndex];
		BudDirectionAttribute[NewPointIndex].Array = BudDirectionAttribute[PrevPointIndex].Array;
		BudStatusAttribute[NewPointIndex].Array = BudStatusAttribute[PrevPointIndex].Array;
		BudLateralMeristemAttribute[NewPointIndex].Array = BudLateralMeristemAttribute[PrevPointIndex].Array;
		PointBranchGradientAttribute[NewPointIndex] = PointBranchGradientAttribute[PrevPointIndex];
		BudHormoneLevelsAttribute[NewPointIndex].Array = BudHormoneLevelsAttribute[PrevPointIndex].Array;
		PlantGradientAttribute[NewPointIndex] = PlantGradientAttribute[PrevPointIndex];
		BudNumberAttribute[NewPointIndex] = NewBudNumber;
		NjordPixelIndexAttribute[NewPointIndex] = NjordPixelIndexAttribute[PrevPointIndex];
		BudLightDetectedAttribute[NewPointIndex].Array = BudLightDetectedAttribute[PrevPointIndex].Array;
		BudDevelopmentAttribute[NewPointIndex].Array = BudDevelopmentAttribute[PrevPointIndex].Array;

		NewBudNumber++;
	}

	return true;
}