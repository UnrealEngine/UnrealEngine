// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Utils/PVAttributes.h"

namespace PV::AttributesHelper
{
	template<typename... TAttributeViews>
	bool ValidateAttributeCollection(TAttributeViews... Attributes)
	{
		TMap<FName, int32> GroupSizes;
		GroupSizes.Reserve(sizeof...(TAttributeViews));

		bool bIsValid = true;
		auto AddEntry = [&GroupSizes, &bIsValid](auto Attr)
		{
			if (!Attr.IsValid())
			{
				bIsValid = false;
				return;
			}

			const FName GroupName = std::remove_reference_t<decltype(Attr)>::GroupName;
			const int32 Size = Attr.Num();
			if (const int32* ExistingSize = GroupSizes.Find(GroupName))
			{
				bIsValid &= (*ExistingSize == Size);
			}
			else
			{
				GroupSizes.Add(GroupName, Size);
			}
		};

		(AddEntry(Attributes), ...);

		return bIsValid;
	}

	struct FComputeBudNumbersAttributes
	{
		FPointBudNumberAttributeView PointBudNumber;
		FBranchSourceBudNumberAttributeView BranchSourceBudNumber;
		FBranchPointsAttributeConstView BranchPoints;

		FComputeBudNumbersAttributes(
			FPointBudNumberAttributeView InPointBudNumber,
			FBranchSourceBudNumberAttributeView InBranchSourceBudNumber,
			FBranchPointsAttributeConstView InBranchPoints)
			: PointBudNumber(InPointBudNumber)
			, BranchSourceBudNumber(InBranchSourceBudNumber)
			, BranchPoints(InBranchPoints)
		{}

		FComputeBudNumbersAttributes(FManagedArrayCollection& InCollection)
			: PointBudNumber(FPointBudNumberAttribute::FindAttribute(InCollection))
			, BranchSourceBudNumber(FBranchSourceBudNumberAttribute::FindAttribute(InCollection))
			, BranchPoints(FBranchPointsAttribute::FindAttribute(InCollection))
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointBudNumber, BranchSourceBudNumber, BranchPoints);
		}
	};

	// Re-computes the point bud numbers and writes them to the BudNumber and BranchSourceBudNumber attributes.
	PROCEDURALVEGETATION_API extern void ComputeBudNumbers(const FComputeBudNumbersAttributes& InAttributes);

	struct FComputeNjordPixelIndexAttributes
	{
		PV::FPointNjordPixelIndexAttributeView PointNjordPixelIndex;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;

		FComputeNjordPixelIndexAttributes(
			PV::FPointNjordPixelIndexAttributeView InPointNjordPixelIndex,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren)
			: PointNjordPixelIndex(InPointNjordPixelIndex)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
		{
		}

		FComputeNjordPixelIndexAttributes(FManagedArrayCollection& InCollection)
			: PointNjordPixelIndex(PV::FPointNjordPixelIndexAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointNjordPixelIndex, BranchPoints, BranchParentNumber, BranchNumber, BranchChildren);
		}
	};

	// Re-computes all njord pixel indices and writes them to the NjordPixelIndexAttribute.
	PROCEDURALVEGETATION_API extern void ComputeNjordPixelIndex(const FComputeNjordPixelIndexAttributes& InAttributes);

	struct FComputeLengthFromRootAttributes
	{
		PV::FPointLengthFromRootAttributeView PointLengthFromRoot;
		PV::FPointLengthFromSeedAttributeView PointLengthFromSeed;
		PV::FPointPositionAttributeConstView PointPosition;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;

		FComputeLengthFromRootAttributes(
			PV::FPointLengthFromRootAttributeView InPointLengthFromRoot,
			PV::FPointLengthFromSeedAttributeView InPointLengthFromSeed,
			PV::FPointPositionAttributeConstView InPointPosition,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren)
			: PointLengthFromRoot(InPointLengthFromRoot)
			, PointLengthFromSeed(InPointLengthFromSeed)
			, PointPosition(InPointPosition)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
		{
		}

		FComputeLengthFromRootAttributes(FManagedArrayCollection& Collection)
			: PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(Collection))
			, PointLengthFromSeed(PV::FPointLengthFromSeedAttribute::FindAttribute(Collection))
			, PointPosition(PV::FPointPositionAttribute::FindAttribute(Collection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(Collection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(Collection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(Collection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(Collection))
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointLengthFromRoot, PointLengthFromSeed, PointPosition, BranchPoints, BranchParentNumber, BranchNumber, BranchChildren);
		}
	};

	// Re-computes the length from root and length from seed for all points.
	PROCEDURALVEGETATION_API extern void ComputeLengthFromRoot(const FComputeLengthFromRootAttributes& InAttributes);

	struct FComputeBudDevelopmentAttributes
	{
		PV::FBudDevelopmentAttributeView BudDevelopment;
		PV::FPointPlantGradientAttributeConstView PointPlantGradient;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchParentsAttributeConstView BranchParents;
		PV::FBranchNumberAttributeConstView BranchNumber;

		FComputeBudDevelopmentAttributes(
			PV::FBudDevelopmentAttributeView InBudDevelopment,
			PV::FPointPlantGradientAttributeConstView InPointPlantGradient,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchParentsAttributeConstView InBranchParents,
			PV::FBranchNumberAttributeConstView InBranchNumber)
			: BudDevelopment(InBudDevelopment)
			, PointPlantGradient(InPointPlantGradient)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchParents(InBranchParents)
			, BranchNumber(InBranchNumber)
		{}

		FComputeBudDevelopmentAttributes(FManagedArrayCollection& InCollection)
			: BudDevelopment(PV::FBudDevelopmentAttribute::FindAttribute(InCollection))
			, PointPlantGradient(PV::FPointPlantGradientAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchParents(PV::FBranchParentsAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(BudDevelopment, PointPlantGradient, BranchPoints, BranchParentNumber, BranchParents, BranchNumber);
		}
	};

	// Re-computes bud development for all points using the existing branch hierarchy and plant gradient. 
	PROCEDURALVEGETATION_API extern void ComputeBudDevelopment(const FComputeBudDevelopmentAttributes& InAttributes);

	struct FComputeBudDirectionsAttributes
	{
		PV::FBudDirectionAttributeView BudDirection;
		PV::FPointPositionAttributeConstView PointPosition;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchPointsAttributeConstView BranchPoints;

		FComputeBudDirectionsAttributes(
			PV::FBudDirectionAttributeView InBudDirection,
			PV::FPointPositionAttributeConstView InPointPosition,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot,
			PV::FBranchChildrenAttributeConstView InBranchChildren,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchPointsAttributeConstView InBranchPoints)
			: BudDirection(InBudDirection)
			, PointPosition(InPointPosition)
			, PointLengthFromRoot(InPointLengthFromRoot)
			, BranchChildren(InBranchChildren)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchPoints(InBranchPoints)
		{}

		FComputeBudDirectionsAttributes(FManagedArrayCollection& InCollection)
			: BudDirection(PV::FBudDirectionAttribute::FindAttribute(InCollection))
			, PointPosition(PV::FPointPositionAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(BudDirection, PointPosition, PointLengthFromRoot, BranchChildren, BranchParentNumber, BranchNumber, BranchPoints);
		}
	};

	// Re-computes the bud directions for all points.
	PROCEDURALVEGETATION_API extern void ComputeBudDirections(const FComputeBudDirectionsAttributes& InAttributes);

	struct FComputeBudHormoneLevelsAttributes
	{
		PV::FBudHormoneLevelsAttributeView BudHormoneLevels;
		PV::FPointPlantGradientAttributeConstView PointPlantGradient;

		bool IsValid() const
		{
			return ValidateAttributeCollection(BudHormoneLevels, PointPlantGradient);
		}
	};

	// Re-computes the bud hormone levels using the plant gradient for all points.
	PROCEDURALVEGETATION_API extern void ComputeBudHormoneLevels(const FComputeBudHormoneLevelsAttributes& InAttributes);

	struct FComputeGradientsAttributes
	{
		PV::FPointGroundGradientAttributeView PointGroundGradient;
		PV::FPointScaleGradientAttributeView PointScaleGradient;
		PV::FPointPlantGradientAttributeView PointPlantGradient;
		PV::FPointBranchGradientAttributeView PointBranchGradient;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;
		PV::FPointScaleAttributeConstView PointScale;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;

		FComputeGradientsAttributes(
			PV::FPointGroundGradientAttributeView InPointGroundGradient,
			PV::FPointScaleGradientAttributeView InPointScaleGradient,
			PV::FPointPlantGradientAttributeView InPointPlantGradient,
			PV::FPointBranchGradientAttributeView InPointBranchGradient,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot,
			PV::FPointScaleAttributeConstView InPointScale,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren)
			: PointGroundGradient(InPointGroundGradient)
			, PointScaleGradient(InPointScaleGradient)
			, PointPlantGradient(InPointPlantGradient)
			, PointBranchGradient(InPointBranchGradient)
			, PointLengthFromRoot(InPointLengthFromRoot)
			, PointScale(InPointScale)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
		{
		}

		FComputeGradientsAttributes(FManagedArrayCollection& InCollection)
			: PointGroundGradient(PV::FPointGroundGradientAttribute::FindAttribute(InCollection))
			, PointScaleGradient(PV::FPointScaleGradientAttribute::FindAttribute(InCollection))
			, PointPlantGradient(PV::FPointPlantGradientAttribute::FindAttribute(InCollection))
			, PointBranchGradient(PV::FPointBranchGradientAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))
			, PointScale(PV::FPointScaleAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointGroundGradient, PointScaleGradient, PointPlantGradient, PointBranchGradient, PointLengthFromRoot, PointScale, BranchPoints, BranchParentNumber, BranchNumber, BranchChildren);
		}
	};

	// Re-computes the point- ground gradient, scale gradient, plant gradient, and branch gradient.
	PROCEDURALVEGETATION_API extern void ComputeGradients(const FComputeGradientsAttributes& InAttributes);

	struct FComputePointGroundGradientAttributes
	{
		PV::FPointGroundGradientAttributeView PointGroundGradient;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;

		FComputePointGroundGradientAttributes(const FComputeGradientsAttributes& InComputeGradientsAttributes)
			: PointGroundGradient(InComputeGradientsAttributes.PointGroundGradient)
			, PointLengthFromRoot(InComputeGradientsAttributes.PointLengthFromRoot)
		{
		}

		FComputePointGroundGradientAttributes(
			PV::FPointGroundGradientAttributeView InPointGroundGradient,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot)
			: PointGroundGradient(InPointGroundGradient)
			, PointLengthFromRoot(InPointLengthFromRoot)
		{
		}

		FComputePointGroundGradientAttributes(FManagedArrayCollection& InCollection)
			: PointGroundGradient(PV::FPointGroundGradientAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const { return ValidateAttributeCollection(PointGroundGradient, PointLengthFromRoot); }
	};

	PROCEDURALVEGETATION_API extern void ComputePointGroundGradient(const FComputePointGroundGradientAttributes& InAttributes);

	struct FComputePointScaleGradientAttributes
	{
		PV::FPointScaleGradientAttributeView PointScaleGradient;
		PV::FPointScaleAttributeConstView PointScale;

		FComputePointScaleGradientAttributes(const FComputeGradientsAttributes& InComputeGradientsAttributes)
			: PointScaleGradient(InComputeGradientsAttributes.PointScaleGradient)
			, PointScale(InComputeGradientsAttributes.PointScale)
		{
		}

		FComputePointScaleGradientAttributes(
			PV::FPointScaleGradientAttributeView InPointScaleGradient,
			PV::FPointScaleAttributeConstView InPointScale)
			: PointScaleGradient(InPointScaleGradient)
			, PointScale(InPointScale)
		{
		}

		FComputePointScaleGradientAttributes(FManagedArrayCollection& InCollection)
			: PointScaleGradient(PV::FPointScaleGradientAttribute::FindAttribute(InCollection))
			, PointScale(PV::FPointScaleAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const { return ValidateAttributeCollection(PointScaleGradient, PointScale); }
	};

	PROCEDURALVEGETATION_API extern void ComputePointScaleGradient(const FComputePointScaleGradientAttributes& InAttributes);

	struct FComputePointPlantAndBranchGradientAttributes
	{
		PV::FPointPlantGradientAttributeView PointPlantGradient;
		PV::FPointBranchGradientAttributeView PointBranchGradient;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;

		FComputePointPlantAndBranchGradientAttributes(const FComputeGradientsAttributes& InComputeGradientsAttributes)
			: PointPlantGradient(InComputeGradientsAttributes.PointPlantGradient)
			, PointBranchGradient(InComputeGradientsAttributes.PointBranchGradient)
			, BranchPoints(InComputeGradientsAttributes.BranchPoints)
			, BranchParentNumber(InComputeGradientsAttributes.BranchParentNumber)
			, BranchNumber(InComputeGradientsAttributes.BranchNumber)
			, BranchChildren(InComputeGradientsAttributes.BranchChildren)
		{
		}

		FComputePointPlantAndBranchGradientAttributes(
			PV::FPointPlantGradientAttributeView InPointPlantGradient,
			PV::FPointBranchGradientAttributeView InPointBranchGradient,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren)
			: PointPlantGradient(InPointPlantGradient)
			, PointBranchGradient(InPointBranchGradient)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
		{
		}

		FComputePointPlantAndBranchGradientAttributes(FManagedArrayCollection& InCollection)
			: PointPlantGradient(PV::FPointPlantGradientAttribute::FindAttribute(InCollection))
			, PointBranchGradient(PV::FPointBranchGradientAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointPlantGradient, PointBranchGradient, BranchPoints, BranchParentNumber, BranchNumber, BranchChildren);
		}
	};

	PROCEDURALVEGETATION_API extern void ComputePointPlantAndBranchGradient(const FComputePointPlantAndBranchGradientAttributes& InAttributes);

	struct FComputeBudStatusAttributes
	{ 
		PV::FBudStatusAttributeView BudStatus;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;

		FComputeBudStatusAttributes(PV::FBudStatusAttributeView InBudStatus,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot)
			: BudStatus(InBudStatus)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
			, PointLengthFromRoot(InPointLengthFromRoot)
		{
		}

		FComputeBudStatusAttributes(FManagedArrayCollection& InCollection)
			: BudStatus(PV::FBudStatusAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))		
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(BudStatus, BranchPoints, BranchParentNumber, BranchNumber, BranchChildren, PointLengthFromRoot);
		}
	};

	// Re-computes the bud status for all points.
	PROCEDURALVEGETATION_API extern void ComputeBudStatus(const FComputeBudStatusAttributes& InAttributes);

	struct FComputeBudLateralMeristemAttributes
	{
		PV::FBudLateralMeristemAttributeView BudLateralMeristem;
		PV::FPointPositionAttributeConstView PointPosition;
		PV::FPointScaleAttributeConstView PointScale;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;
		PV::FBudDirectionAttributeConstView BudDirection;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FBranchNumberAttributeConstView BranchNumber;

		FComputeBudLateralMeristemAttributes(FManagedArrayCollection& InCollection)
			: BudLateralMeristem(PV::FBudLateralMeristemAttribute::FindAttribute(InCollection))
			, PointPosition(PV::FPointPositionAttribute::FindAttribute(InCollection))
			, PointScale(PV::FPointScaleAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))
			, BudDirection(PV::FBudDirectionAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
		{
		}

		FComputeBudLateralMeristemAttributes(
			PV::FBudLateralMeristemAttributeView InBudLateralMeristem,
			PV::FPointPositionAttributeConstView InPointPosition,
			PV::FPointScaleAttributeConstView InPointScale,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot,
			PV::FBudDirectionAttributeConstView InBudDirection,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren,
			PV::FBranchNumberAttributeConstView InBranchNumber)
			: BudLateralMeristem(InBudLateralMeristem)
			, PointPosition(InPointPosition)
			, PointScale(InPointScale)
			, PointLengthFromRoot(InPointLengthFromRoot)
			, BudDirection(InBudDirection)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchChildren(InBranchChildren)
			, BranchNumber(InBranchNumber)
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(BudLateralMeristem, PointPosition, PointScale, PointLengthFromRoot, BudDirection, BranchPoints, BranchParentNumber, BranchChildren, BranchNumber);
		}
	};

	// Re-computes the bud lateral meristem for all points.
	PROCEDURALVEGETATION_API extern void ComputeBudLateralMeristem(const FComputeBudLateralMeristemAttributes& InAttributes);

	// Re-computes the bud light detected for all points.
	PROCEDURALVEGETATION_API extern void ComputeBudLightDetected(PV::FBudLightDetectedAttributeView BudLightDetectedAttribute);

	struct FComputeBranchHierarchyNumberAttributes
	{
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchNumberAttributeConstView BranchNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FBranchHierarchyNumberAttributeView BranchHierarchyNumber;

		FComputeBranchHierarchyNumberAttributes(
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchNumberAttributeConstView InBranchNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren,
			PV::FBranchHierarchyNumberAttributeView InBranchHierarchyNumber)
			: BranchParentNumber(InBranchParentNumber)
			, BranchNumber(InBranchNumber)
			, BranchChildren(InBranchChildren)
			, BranchHierarchyNumber(InBranchHierarchyNumber)
		{
		}

		FComputeBranchHierarchyNumberAttributes(FManagedArrayCollection& InCollection)
			: BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
			, BranchHierarchyNumber(PV::FBranchHierarchyNumberAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(BranchParentNumber, BranchNumber, BranchChildren, BranchHierarchyNumber);
		}
	};

	// Re-computes the BranchHierarchyNumber attribute given an already existing branch hierarchy.
	PROCEDURALVEGETATION_API extern void ComputeBranchHierarchyNumbers(const FComputeBranchHierarchyNumberAttributes& InAttributes);

	struct FComputeSmoothedPointScalesAttributes
	{
		PV::FPointScaleAttributeView PointScale;
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;
		PV::FBranchPointsAttributeConstView BranchPoints;
		PV::FBranchParentNumberAttributeConstView BranchParentNumber;
		PV::FBranchChildrenAttributeConstView BranchChildren;
		PV::FBranchNumberAttributeConstView BranchNumber;

		FComputeSmoothedPointScalesAttributes(
			PV::FPointScaleAttributeView InPointScale,
			PV::FPointLengthFromRootAttributeConstView InPointLengthFromRoot,
			PV::FBranchPointsAttributeConstView InBranchPoints,
			PV::FBranchParentNumberAttributeConstView InBranchParentNumber,
			PV::FBranchChildrenAttributeConstView InBranchChildren,
			PV::FBranchNumberAttributeConstView InBranchNumber)
			: PointScale(InPointScale)
			, PointLengthFromRoot(InPointLengthFromRoot)
			, BranchPoints(InBranchPoints)
			, BranchParentNumber(InBranchParentNumber)
			, BranchChildren(InBranchChildren)
			, BranchNumber(InBranchNumber)
		{
		}

		FComputeSmoothedPointScalesAttributes(FManagedArrayCollection& InCollection)
			: PointScale(PV::FPointScaleAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InCollection))
			, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InCollection))
			, BranchNumber(PV::FBranchNumberAttribute::FindAttribute(InCollection))
		{
		}

		bool IsValid() const
		{
			return ValidateAttributeCollection(PointScale, PointLengthFromRoot, BranchPoints, BranchParentNumber, BranchChildren, BranchNumber);
		}
	};

	// Smooths the existing point scales across the branch hierarchy and writes the results back to the PointScale attribute.
	// Expects the PointScale attribute to already contain valid scale values prior to calling this function.
	PROCEDURALVEGETATION_API extern void ComputeSmoothedPointScales(const FComputeSmoothedPointScalesAttributes& InAttributes);

	struct FSplitFusedPointsAttributes
	{
		FBranchParentNumberAttributeConstView BranchParentNumber;
		FBranchNumberAttributeConstView BranchNumber;
		FBranchPointsAttributeView BranchPoints;

		FPointPositionAttributeAccessor PointPosition;
		FPointLengthFromRootAttributeAccessor PointLengthFromRoot;
		FPointLengthFromSeedAttributeAccessor PointLengthFromSeed;
		FPointScaleGradientAttributeAccessor PointScaleGradient;
		FPointHullGradientAttributeAccessor PointHullGradient;
		FPointMainTrunkGradientAttributeAccessor PointMainTrunkGradient;
		FPointGroundGradientAttributeAccessor PointGroundGradient;
		FPointScaleAttributeAccessor PointScale;
		FBudDirectionAttributeAccessor BudDirection;
		FBudStatusAttributeAccessor BudStatus;
		FBudLateralMeristemAttributeAccessor BudLateralMeristem;
		FPointBranchGradientAttributeAccessor PointBranchGradient;
		FBudHormoneLevelsAttributeAccessor BudHormoneLevels;
		FPointPlantGradientAttributeAccessor PointPlantGradient;
		FPointBudNumberAttributeAccessor PointBudNumber;
		FPointNjordPixelIndexAttributeAccessor PointNjordPixelIndex;
		FBudLightDetectedAttributeAccessor BudLightDetected;
		FBudDevelopmentAttributeAccessor BudDevelopment;

		FSplitFusedPointsAttributes(FSplitFusedPointsAttributes&&) = default;
		FSplitFusedPointsAttributes(FManagedArrayCollection& InCollection)
			: BranchParentNumber(FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchNumber(FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchPoints(FBranchPointsAttribute::FindAttribute(InCollection))
			, PointPosition(InCollection)
			, PointLengthFromRoot(InCollection)
			, PointLengthFromSeed(InCollection)
			, PointScaleGradient(InCollection)
			, PointHullGradient(InCollection)
			, PointMainTrunkGradient(InCollection)
			, PointGroundGradient(InCollection)
			, PointScale(InCollection)
			, BudDirection(InCollection)
			, BudStatus(InCollection)
			, BudLateralMeristem(InCollection)
			, PointBranchGradient(InCollection)
			, BudHormoneLevels(InCollection)
			, PointPlantGradient(InCollection)
			, PointBudNumber(InCollection)
			, PointNjordPixelIndex(InCollection)
			, BudLightDetected(InCollection)
			, BudDevelopment(InCollection)
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(
				BranchParentNumber,
				BranchNumber,
				BranchPoints,
				PointPosition.GetConstView(),
				PointLengthFromRoot.GetConstView(),
				PointLengthFromSeed.GetConstView(),
				PointScaleGradient.GetConstView(),
				PointHullGradient.GetConstView(),
				PointMainTrunkGradient.GetConstView(),
				PointGroundGradient.GetConstView(),
				PointScale.GetConstView(),
				BudDirection.GetConstView(),
				BudStatus.GetConstView(),
				BudLateralMeristem.GetConstView(),
				PointBranchGradient.GetConstView(),
				BudHormoneLevels.GetConstView(),
				PointPlantGradient.GetConstView(),
				PointBudNumber.GetConstView(),
				PointNjordPixelIndex.GetConstView(),
				BudLightDetected.GetConstView(),
				BudDevelopment.GetConstView()
			);
		}
	};

	// Converts a growth data collection with fused points to a split points collection.
	// Will not validate that the input collection has fused points.
	// NOTE: Assumes input collection is valid growth data.
	PROCEDURALVEGETATION_API extern bool SplitFusedPoints(FSplitFusedPointsAttributes InAttributes);

	struct FRecomputeGrowthDataAttributes
	{
		FPointPositionAttributeConstView PointPosition;
		FBranchPointsAttributeConstView BranchPoints;
		FBranchParentNumberAttributeConstView BranchParentNumber;
		FBranchParentsAttributeConstView BranchParents;
		FBranchNumberAttributeConstView BranchNumber;
		FBranchChildrenAttributeConstView BranchChildren;
		FBranchHierarchyNumberAttributeConstView BranchHierarchyNumber;
		FBranchPlantNumberAttributeConstView BranchPlantNumber;
		FPointScaleAttributeView PointScale;
		FPointBudNumberAttributeView PointBudNumber;
		FBranchSourceBudNumberAttributeView BranchSourceBudNumber;
		FPointNjordPixelIndexAttributeView PointNjordPixelIndex;
		FPointLengthFromRootAttributeView PointLengthFromRoot;
		FPointLengthFromSeedAttributeView PointLengthFromSeed;
		FBudDirectionAttributeView BudDirection;
		FBudLightDetectedAttributeView BudLightDetected;
		FBudLateralMeristemAttributeView BudLateralMeristem;
		FPointGroundGradientAttributeView PointGroundGradient;
		FPointScaleGradientAttributeView PointScaleGradient;
		FPointPlantGradientAttributeView PointPlantGradient;
		FPointBranchGradientAttributeView PointBranchGradient;
		FBudDevelopmentAttributeView BudDevelopment;
		FBudHormoneLevelsAttributeView BudHormoneLevels;
		FBudStatusAttributeView BudStatus;

		FRecomputeGrowthDataAttributes() = default;
		FRecomputeGrowthDataAttributes(FManagedArrayCollection& InCollection)
			: PointPosition(FPointPositionAttribute::FindAttribute(InCollection))
			, BranchPoints(FBranchPointsAttribute::FindAttribute(InCollection))
			, BranchParentNumber(FBranchParentNumberAttribute::FindAttribute(InCollection))
			, BranchParents(FBranchParentsAttribute::FindAttribute(InCollection))
			, BranchNumber(FBranchNumberAttribute::FindAttribute(InCollection))
			, BranchChildren(FBranchChildrenAttribute::FindAttribute(InCollection))
			, BranchHierarchyNumber(FBranchHierarchyNumberAttribute::FindAttribute(InCollection))
			, BranchPlantNumber(FBranchPlantNumberAttribute::FindAttribute(InCollection))
			, PointScale(FPointScaleAttribute::FindAttribute(InCollection))
			, PointBudNumber(FPointBudNumberAttribute::FindAttribute(InCollection))
			, BranchSourceBudNumber(FBranchSourceBudNumberAttribute::FindAttribute(InCollection))
			, PointNjordPixelIndex(FPointNjordPixelIndexAttribute::FindAttribute(InCollection))
			, PointLengthFromRoot(FPointLengthFromRootAttribute::FindAttribute(InCollection))
			, PointLengthFromSeed(FPointLengthFromSeedAttribute::FindAttribute(InCollection))
			, BudDirection(FBudDirectionAttribute::FindAttribute(InCollection))
			, BudLightDetected(FBudLightDetectedAttribute::FindAttribute(InCollection))
			, BudLateralMeristem(FBudLateralMeristemAttribute::FindAttribute(InCollection))
			, PointGroundGradient(FPointGroundGradientAttribute::FindAttribute(InCollection))
			, PointScaleGradient(FPointScaleGradientAttribute::FindAttribute(InCollection))
			, PointPlantGradient(FPointPlantGradientAttribute::FindAttribute(InCollection))
			, PointBranchGradient(FPointBranchGradientAttribute::FindAttribute(InCollection))
			, BudDevelopment(FBudDevelopmentAttribute::FindAttribute(InCollection))
			, BudHormoneLevels(FBudHormoneLevelsAttribute::FindAttribute(InCollection))
			, BudStatus(FBudStatusAttribute::FindAttribute(InCollection))
		{}

		bool IsValid() const
		{
			return ValidateAttributeCollection(
				PointPosition,
				BranchPoints,
				BranchParentNumber,
				BranchParents,
				BranchNumber,
				BranchChildren,
				BranchHierarchyNumber,
				BranchPlantNumber,
				PointScale,
				PointBudNumber,
				BranchSourceBudNumber,
				PointNjordPixelIndex,
				PointLengthFromRoot,
				PointLengthFromSeed,
				BudDirection,
				BudLightDetected,
				BudLateralMeristem,
				PointGroundGradient,
				PointScaleGradient,
				PointPlantGradient,
				PointBranchGradient,
				BudDevelopment,
				BudHormoneLevels,
				BudStatus
			);
		}
	};

	PROCEDURALVEGETATION_API extern bool RecomputeAllGrowthDataAttributes(const FRecomputeGrowthDataAttributes& InAttributes);
}
