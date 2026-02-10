// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "HAL/PreprocessorHelpers.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Tests/PVTestsCommon.h"
#include "Tests/PVMockTree.h"
#include "Importer/PVImportHelpers.h"

#include "Facades/PVAttributesNames.h"

#define PV_IMPORTER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Importer, TestName)

namespace PVMockTree
{
	FPVBranchHierarchyDescription CreateBranchHierarchyDescription()
	{
		return PV::ImportHelper::CreateBranchHierarchyFromPoints(PVMockTree::Points, PVMockTree::PointsRadii, PVMockTree::BranchPointIndices);
	}
}

PV_IMPORTER_TEST(FillAttributesFromBranchHierarchy)
{
	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();

	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection ExpectedCollection;
	PV::ImportHelper::CreateEmptyGrowthData(ExpectedCollection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);

	auto ExpectedPointPositionAttribute = PV::FPointPositionAttribute::GetAttribute(ExpectedCollection);
	auto ExpectedBranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(ExpectedCollection);
	auto ExpectedBranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(ExpectedCollection);
	auto ExpectedBranchParentsAttribute = PV::FBranchParentsAttribute::GetAttribute(ExpectedCollection);
	auto ExpectedBranchChildrenAttribute = PV::FBranchChildrenAttribute::GetAttribute(ExpectedCollection);

	// Init Expected Point Attributes
	{
		ExpectedPointPositionAttribute[0] = PVMockTree::Point0;
		ExpectedPointPositionAttribute[1] = PVMockTree::Point1;
		ExpectedPointPositionAttribute[2] = PVMockTree::Point2;
		ExpectedPointPositionAttribute[3] = PVMockTree::Point3;
		ExpectedPointPositionAttribute[4] = PVMockTree::Point4;
		ExpectedPointPositionAttribute[5] = PVMockTree::Point5;
		ExpectedPointPositionAttribute[6] = PVMockTree::Point6;
		ExpectedPointPositionAttribute[7] = PVMockTree::Point7;
		ExpectedPointPositionAttribute[8] = PVMockTree::Point8;
		ExpectedPointPositionAttribute[9] = PVMockTree::Point9;
		ExpectedPointPositionAttribute[10] = PVMockTree::Point10;
		ExpectedPointPositionAttribute[11] = PVMockTree::Point11;
	}

	// Init Expected Branch attributes
	{
		ExpectedBranchPointsAttribute[0] = PVMockTree::Branch0_PointIndices;
		ExpectedBranchPointsAttribute[1] = PVMockTree::Branch1_PointIndices;
		ExpectedBranchPointsAttribute[2] = PVMockTree::Branch2_PointIndices;
		ExpectedBranchPointsAttribute[3] = PVMockTree::Branch3_PointIndices;

		ExpectedBranchParentNumberAttribute[0] = 0;
		ExpectedBranchParentNumberAttribute[1] = PVMockTree::Branch0_BranchNumber;
		ExpectedBranchParentNumberAttribute[2] = PVMockTree::Branch1_BranchNumber;
		ExpectedBranchParentNumberAttribute[3] = PVMockTree::Branch0_BranchNumber;

		ExpectedBranchParentsAttribute[0] = { };
		ExpectedBranchParentsAttribute[1] = { PVMockTree::Branch0_BranchNumber };
		ExpectedBranchParentsAttribute[2] = { PVMockTree::Branch0_BranchNumber, PVMockTree::Branch1_BranchNumber };
		ExpectedBranchParentsAttribute[3] = { PVMockTree::Branch0_BranchNumber };

		ExpectedBranchChildrenAttribute[0] = { PVMockTree::Branch1_BranchNumber, PVMockTree::Branch3_BranchNumber };
		ExpectedBranchChildrenAttribute[1] = { PVMockTree::Branch2_BranchNumber };
		ExpectedBranchChildrenAttribute[2] = { };
		ExpectedBranchChildrenAttribute[3] = { };
	}

	FManagedArrayCollection ActualCollection;
	PV::ImportHelper::CreateEmptyGrowthData(ActualCollection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);

	UTEST_EQUAL("CorrectNrOfPointsInGroup", ActualCollection.NumElements(PV::GroupNames::PointGroup), NumBranchPoints);
	UTEST_EQUAL("CorrectNrOfBranchesInGroup", ActualCollection.NumElements(PV::GroupNames::BranchGroup), NumBranches);

	PV::ImportHelper::FillAttributesFromBranchHierarchy(ActualCollection, { BranchHierarchy });

	const auto& ActualPointPositionAttribute = PV::FPointPositionAttribute::GetAttribute(ActualCollection);
	const auto& ActualBranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(ActualCollection);
	const auto& ActualBranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(ActualCollection);
	const auto& ActualBranchParentsAttribute = PV::FBranchParentsAttribute::GetAttribute(ActualCollection);
	const auto& ActualBranchChildrenAttribute = PV::FBranchChildrenAttribute::GetAttribute(ActualCollection);

	// Validate that the points are correctly indexed and in the correct location
	UTEST_TRUE("PointPosition0",  ActualPointPositionAttribute[0].Equals(ExpectedPointPositionAttribute[0]));
	UTEST_TRUE("PointPosition1",  ActualPointPositionAttribute[1].Equals(ExpectedPointPositionAttribute[1]));
	UTEST_TRUE("PointPosition2",  ActualPointPositionAttribute[2].Equals(ExpectedPointPositionAttribute[2]));
	UTEST_TRUE("PointPosition3",  ActualPointPositionAttribute[3].Equals(ExpectedPointPositionAttribute[3]));
	UTEST_TRUE("PointPosition4",  ActualPointPositionAttribute[4].Equals(ExpectedPointPositionAttribute[4]));
	UTEST_TRUE("PointPosition5",  ActualPointPositionAttribute[5].Equals(ExpectedPointPositionAttribute[5]));
	UTEST_TRUE("PointPosition6",  ActualPointPositionAttribute[6].Equals(ExpectedPointPositionAttribute[6]));
	UTEST_TRUE("PointPosition7",  ActualPointPositionAttribute[7].Equals(ExpectedPointPositionAttribute[7]));
	UTEST_TRUE("PointPosition8",  ActualPointPositionAttribute[8].Equals(ExpectedPointPositionAttribute[8]));
	UTEST_TRUE("PointPosition9",  ActualPointPositionAttribute[9].Equals(ExpectedPointPositionAttribute[9]));
	UTEST_TRUE("PointPosition10", ActualPointPositionAttribute[10].Equals(ExpectedPointPositionAttribute[10]));
	UTEST_TRUE("PointPosition11", ActualPointPositionAttribute[11].Equals(ExpectedPointPositionAttribute[11]));

	// Validate that the branch point indices are correct
	UTEST_EQUAL("BranchPoints0", ActualBranchPointsAttribute[0], ExpectedBranchPointsAttribute[0]);
	UTEST_EQUAL("BranchPoints1", ActualBranchPointsAttribute[1], ExpectedBranchPointsAttribute[1]);
	UTEST_EQUAL("BranchPoints2", ActualBranchPointsAttribute[2], ExpectedBranchPointsAttribute[2]);
	UTEST_EQUAL("BranchPoints3", ActualBranchPointsAttribute[3], ExpectedBranchPointsAttribute[3]);

	// Validate that the branch parents are correct
	UTEST_EQUAL("ParentBranchNumber0", ActualBranchParentNumberAttribute[0], ExpectedBranchParentNumberAttribute[0]);
	UTEST_EQUAL("ParentBranchNumber1", ActualBranchParentNumberAttribute[1], ExpectedBranchParentNumberAttribute[1]);
	UTEST_EQUAL("ParentBranchNumber2", ActualBranchParentNumberAttribute[2], ExpectedBranchParentNumberAttribute[2]);
	UTEST_EQUAL("ParentBranchNumber3", ActualBranchParentNumberAttribute[3], ExpectedBranchParentNumberAttribute[3]);
	UTEST_EQUAL("BranchParents0", ActualBranchParentsAttribute[0], ExpectedBranchParentsAttribute[0]);
	UTEST_EQUAL("BranchParents1", ActualBranchParentsAttribute[1], ExpectedBranchParentsAttribute[1]);
	UTEST_EQUAL("BranchParents2", ActualBranchParentsAttribute[2], ExpectedBranchParentsAttribute[2]);
	UTEST_EQUAL("BranchParents3", ActualBranchParentsAttribute[3], ExpectedBranchParentsAttribute[3]);

	// Validate branch children
	UTEST_EQUAL("BranchChildren0", ActualBranchChildrenAttribute[0], ExpectedBranchChildrenAttribute[0]);
	UTEST_EQUAL("BranchChildren1", ActualBranchChildrenAttribute[1], ExpectedBranchChildrenAttribute[1]);
	UTEST_EQUAL("BranchChildren2", ActualBranchChildrenAttribute[2], ExpectedBranchChildrenAttribute[2]);
	UTEST_EQUAL("BranchChildren3", ActualBranchChildrenAttribute[3], ExpectedBranchChildrenAttribute[3]);

	return true;
}

PV_IMPORTER_TEST(ComputeLengthFromRoot)
{
	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();
	
	PV::FPointLengthFromRootAttributeConstView LengthFromRootAttribute = PV::FPointLengthFromRootAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", LengthFromRootAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", LengthFromRootAttribute.Num() >= 12);

	UTEST_NEARLY_EQUAL("Point0_LengthFromRoot",  LengthFromRootAttribute[0],  PVMockTree::Point0_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point1_LengthFromRoot",  LengthFromRootAttribute[1],  PVMockTree::Point1_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point2_LengthFromRoot",  LengthFromRootAttribute[2],  PVMockTree::Point2_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point3_LengthFromRoot",  LengthFromRootAttribute[3],  PVMockTree::Point3_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point4_LengthFromRoot",  LengthFromRootAttribute[4],  PVMockTree::Point4_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point5_LengthFromRoot",  LengthFromRootAttribute[5],  PVMockTree::Point5_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point6_LengthFromRoot",  LengthFromRootAttribute[6],  PVMockTree::Point6_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point7_LengthFromRoot",  LengthFromRootAttribute[7],  PVMockTree::Point7_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point8_LengthFromRoot",  LengthFromRootAttribute[8],  PVMockTree::Point8_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point9_LengthFromRoot",  LengthFromRootAttribute[9],  PVMockTree::Point9_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point10_LengthFromRoot", LengthFromRootAttribute[10], PVMockTree::Point10_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point11_LengthFromRoot", LengthFromRootAttribute[11], PVMockTree::Point11_LengthFromRoot, 0.01f);

	const PV::FPointLengthFromSeedAttributeView LengthFromSeedAttribute = PV::FPointLengthFromSeedAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", LengthFromSeedAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", LengthFromSeedAttribute.Num() >= 12);

	UTEST_NEARLY_EQUAL("Point0_LengthFromRoot",  LengthFromSeedAttribute[0],  PVMockTree::Point0_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point1_LengthFromRoot",  LengthFromSeedAttribute[1],  PVMockTree::Point1_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point2_LengthFromRoot",  LengthFromSeedAttribute[2],  PVMockTree::Point2_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point3_LengthFromRoot",  LengthFromSeedAttribute[3],  PVMockTree::Point3_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point4_LengthFromRoot",  LengthFromSeedAttribute[4],  PVMockTree::Point4_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point5_LengthFromRoot",  LengthFromSeedAttribute[5],  PVMockTree::Point5_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point6_LengthFromRoot",  LengthFromSeedAttribute[6],  PVMockTree::Point6_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point7_LengthFromRoot",  LengthFromSeedAttribute[7],  PVMockTree::Point7_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point8_LengthFromRoot",  LengthFromSeedAttribute[8],  PVMockTree::Point8_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point9_LengthFromRoot",  LengthFromSeedAttribute[9],  PVMockTree::Point9_LengthFromRoot,  0.01f);
	UTEST_NEARLY_EQUAL("Point10_LengthFromRoot", LengthFromSeedAttribute[10], PVMockTree::Point10_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point11_LengthFromRoot", LengthFromSeedAttribute[11], PVMockTree::Point11_LengthFromRoot, 0.01f);

	return true;
}

PV_IMPORTER_TEST(ComputeBudDevelopment)
{
	struct FBudDevelopmentDataLayout
	{
		int32 Generation;
		int32 Age;
		int32 Branch_Age;
		int32 AgeSenescence;
		int32 Light_Senescence;
		int32 Relative_Age;

		bool operator==(const TArray<int32>& Other) const
		{
			return Other.Num() == 6
				&& Other[0] == Generation
				&& Other[1] == Age
				&& Other[2] == Branch_Age
				&& Other[3] == AgeSenescence
				&& Other[4] == Light_Senescence
				&& Other[5] == Relative_Age;
		}
	};

	const FBudDevelopmentDataLayout Point0_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 6,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 6
	};
	const FBudDevelopmentDataLayout Point1_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 5,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 5
	};
	const FBudDevelopmentDataLayout Point2_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 4,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 4
	};
	const FBudDevelopmentDataLayout Point3_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 3,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 3
	};
	const FBudDevelopmentDataLayout Point4_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 2,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 2
	};
	const FBudDevelopmentDataLayout Point5_ExpectedBudDevelopment = {
		.Generation = 1,
		.Age = 1,
		.Branch_Age = 6,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 1
	};
	const FBudDevelopmentDataLayout Point6_ExpectedBudDevelopment = {
		.Generation = 2,
		.Age = 1,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 1
	};
	const FBudDevelopmentDataLayout Point7_ExpectedBudDevelopment = {
		.Generation = 2,
		.Age = 3,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 3
	};
	const FBudDevelopmentDataLayout Point8_ExpectedBudDevelopment = {
		.Generation = 2,
		.Age = 2,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 2
	};
	const FBudDevelopmentDataLayout Point9_ExpectedBudDevelopment = {
		.Generation = 2,
		.Age = 1,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 1
	};
	const FBudDevelopmentDataLayout Point10_ExpectedBudDevelopment = {
		.Generation = 3,
		.Age = 2,
		.Branch_Age = 2,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 2
	};
	const FBudDevelopmentDataLayout Point11_ExpectedBudDevelopment = {
		.Generation = 3,
		.Age = 1,
		.Branch_Age = 2,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 1
	};

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();
	const PV::FBudDevelopmentAttributeConstView BudDevelopmentAttribute = PV::FBudDevelopmentAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudDevelopmentAttribute);
	UTEST_TRUE("Has 12 elements", BudDevelopmentAttribute.Num() >= 12);

	UTEST_TRUE("Point0_BudDevelopment",  BudDevelopmentAttribute[0].Array  == Point0_ExpectedBudDevelopment);
	UTEST_TRUE("Point1_BudDevelopment",  BudDevelopmentAttribute[1].Array  == Point1_ExpectedBudDevelopment);
	UTEST_TRUE("Point2_BudDevelopment",  BudDevelopmentAttribute[2].Array  == Point2_ExpectedBudDevelopment);
	UTEST_TRUE("Point3_BudDevelopment",  BudDevelopmentAttribute[3].Array  == Point3_ExpectedBudDevelopment);
	UTEST_TRUE("Point4_BudDevelopment",  BudDevelopmentAttribute[4].Array  == Point4_ExpectedBudDevelopment);
	UTEST_TRUE("Point5_BudDevelopment",  BudDevelopmentAttribute[5].Array  == Point5_ExpectedBudDevelopment);
	UTEST_TRUE("Point6_BudDevelopment",  BudDevelopmentAttribute[6].Array  == Point6_ExpectedBudDevelopment);
	UTEST_TRUE("Point7_BudDevelopment",  BudDevelopmentAttribute[7].Array  == Point7_ExpectedBudDevelopment);
	UTEST_TRUE("Point8_BudDevelopment",  BudDevelopmentAttribute[8].Array  == Point8_ExpectedBudDevelopment);
	UTEST_TRUE("Point9_BudDevelopment",  BudDevelopmentAttribute[9].Array  == Point9_ExpectedBudDevelopment);
	UTEST_TRUE("Point10_BudDevelopment", BudDevelopmentAttribute[10].Array == Point10_ExpectedBudDevelopment);
	UTEST_TRUE("Point11_BudDevelopment", BudDevelopmentAttribute[11].Array == Point11_ExpectedBudDevelopment);

	return true;
}

PV_IMPORTER_TEST(ComputeGradients)
{
	const float Point0_ExpectedPlantGradient  = 1;
	const float Point1_ExpectedPlantGradient  = 0.8;
	const float Point2_ExpectedPlantGradient  = 0.6;
	const float Point3_ExpectedPlantGradient  = 0.4;
	const float Point4_ExpectedPlantGradient  = 0.2;
	const float Point5_ExpectedPlantGradient  = 0;
	const float Point6_ExpectedPlantGradient  = 0;
	const float Point7_ExpectedPlantGradient  = FMath::Lerp(Point2_ExpectedPlantGradient, 0.f, 1.f / 3);
	const float Point8_ExpectedPlantGradient  = FMath::Lerp(Point2_ExpectedPlantGradient, 0.f, 2.f / 3);
	const float Point9_ExpectedPlantGradient  = 0;
	const float Point10_ExpectedPlantGradient = FMath::Lerp(Point8_ExpectedPlantGradient, 0.f, 1.f / 2);
	const float Point11_ExpectedPlantGradient = 0;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();
	
	const PV::FPointPlantGradientAttributeView PointPlantGradientAttribute = PV::FPointPlantGradientAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", PointPlantGradientAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", PointPlantGradientAttribute.Num() >= 12);

	UTEST_TRUE("Point0_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[0],  Point0_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point1_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[1],  Point1_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point2_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[2],  Point2_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point3_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[3],  Point3_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point4_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[4],  Point4_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point5_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[5],  Point5_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point6_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[6],  Point6_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point7_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[7],  Point7_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point8_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[8],  Point8_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point9_ExpectedPlantGradient",  FMath::IsNearlyEqual(PointPlantGradientAttribute[9],  Point9_ExpectedPlantGradient,  0.01f));
	UTEST_TRUE("Point10_ExpectedPlantGradient", FMath::IsNearlyEqual(PointPlantGradientAttribute[10], Point10_ExpectedPlantGradient, 0.01f));
	UTEST_TRUE("Point11_ExpectedPlantGradient", FMath::IsNearlyEqual(PointPlantGradientAttribute[11], Point11_ExpectedPlantGradient, 0.01f));

	return true;
}

PV_IMPORTER_TEST(ComputeBudStatus)
{
	struct FBudStatusDataLayout {
		int32 ApicalMeristem;
		int32 Codominant;
		int32 Axillary;
		int32 Seed;
		int32 Dormant;
		int32 Triggered;
		int32 NumTriggered;
		int32 Inactive;
		int32 BrokenTip;
		int32 Broken;

		bool operator==(const TArray<int32>& Other) const
		{
			return Other.Num() == 10
				&& ApicalMeristem == Other[0]
				&& Codominant == Other[1]
				&& Axillary == Other[2]
				&& Seed == Other[3]
				&& Dormant == Other[4]
				&& Triggered == Other[5]
				&& NumTriggered == Other[6]
				&& Inactive == Other[7]
				&& BrokenTip == Other[8]
				&& Broken == Other[9];
		}
	};

	const FBudStatusDataLayout Point0_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 1,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point1_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point2_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 1,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point3_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 1,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point4_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point5_ExpectedBudStatus = {
		.ApicalMeristem = 1,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 1,
		.Triggered = 0,
		.NumTriggered = 0,
		.Inactive = 0,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point6_ExpectedBudStatus = {
		.ApicalMeristem = 1,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 1,
		.Triggered = 0,
		.NumTriggered = 0,
		.Inactive = 0,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point7_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point8_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 1,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point9_ExpectedBudStatus = {
		.ApicalMeristem = 1,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 1,
		.Triggered = 0,
		.NumTriggered = 0,
		.Inactive = 0,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point10_ExpectedBudStatus = {
		.ApicalMeristem = 0,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 0,
		.Triggered = 1,
		.NumTriggered = 1,
		.Inactive = 1,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const FBudStatusDataLayout Point11_ExpectedBudStatus = {
		.ApicalMeristem = 1,
		.Codominant = 0,
		.Axillary = 0,
		.Seed = 0,
		.Dormant = 1,
		.Triggered = 0,
		.NumTriggered = 0,
		.Inactive = 0,
		.BrokenTip = 0,
		.Broken = 0,
	};

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const PV::FBudStatusAttributeConstView BudStatusAttribute = PV::FBudStatusAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudStatusAttribute);
	UTEST_TRUE("Has 12 elements", BudStatusAttribute.Num() >= 12);

	UTEST_TRUE("Point0_BudStatus",  BudStatusAttribute[0].Array  == Point0_ExpectedBudStatus);
	UTEST_TRUE("Point1_BudStatus",  BudStatusAttribute[1].Array  == Point1_ExpectedBudStatus);
	UTEST_TRUE("Point2_BudStatus",  BudStatusAttribute[2].Array  == Point2_ExpectedBudStatus);
	UTEST_TRUE("Point3_BudStatus",  BudStatusAttribute[3].Array  == Point3_ExpectedBudStatus);
	UTEST_TRUE("Point4_BudStatus",  BudStatusAttribute[4].Array  == Point4_ExpectedBudStatus);
	UTEST_TRUE("Point5_BudStatus",  BudStatusAttribute[5].Array  == Point5_ExpectedBudStatus);
	UTEST_TRUE("Point6_BudStatus",  BudStatusAttribute[6].Array  == Point6_ExpectedBudStatus);
	UTEST_TRUE("Point7_BudStatus",  BudStatusAttribute[7].Array  == Point7_ExpectedBudStatus);
	UTEST_TRUE("Point8_BudStatus",  BudStatusAttribute[8].Array  == Point8_ExpectedBudStatus);
	UTEST_TRUE("Point9_BudStatus",  BudStatusAttribute[9].Array  == Point9_ExpectedBudStatus);
	UTEST_TRUE("Point10_BudStatus", BudStatusAttribute[10].Array == Point10_ExpectedBudStatus);
	UTEST_TRUE("Point11_BudStatus", BudStatusAttribute[11].Array == Point11_ExpectedBudStatus);

	return true;
}

PV_IMPORTER_TEST(ComputeBudHormoneLevels)
{
	struct FBudHormoneLevelsDataLayout
	{
		float Apical;
		float Axillary;
		float AxillaryInhibition;
		float Radical;
		float Ethylene;
		float Cykininin;

		bool operator==(const TArray<float>& Other) const
		{
			return Other.Num() == 6
				&& FMath::IsNearlyEqual(Other[0], Apical, 0.01f)
				&& FMath::IsNearlyEqual(Other[1], Axillary, 0.01f)
				&& FMath::IsNearlyEqual(Other[2], AxillaryInhibition, 0.01f)
				&& FMath::IsNearlyEqual(Other[3], Radical, 0.01f)
				&& FMath::IsNearlyEqual(Other[4], Ethylene, 0.01f)
				&& FMath::IsNearlyEqual(Other[5], Cykininin, 0.01f);
		}
	};

	const FBudHormoneLevelsDataLayout Point0_ExpectedBudHormoneLevels = {
		.Apical = 0,
		.Axillary = 0,
		.AxillaryInhibition = 0,
		.Radical = 0,
		.Ethylene = 1,
		.Cykininin = 0,
	};
	const FBudHormoneLevelsDataLayout Point5_ExpectedBudHormoneLevels = {
		.Apical = 1,
		.Axillary = 0,
		.AxillaryInhibition = 0,
		.Radical = 0,
		.Ethylene = 0,
		.Cykininin = 0,
	};
	const FBudHormoneLevelsDataLayout Point6_ExpectedBudHormoneLevels = {
		.Apical = 1,
		.Axillary = 0,
		.AxillaryInhibition = 0,
		.Radical = 0,
		.Ethylene = 0,
		.Cykininin = 0,
	};
	const FBudHormoneLevelsDataLayout Point9_ExpectedBudHormoneLevels = {
		.Apical = 1,
		.Axillary = 0,
		.AxillaryInhibition = 0,
		.Radical = 0,
		.Ethylene = 0,
		.Cykininin = 0,
	};
	const FBudHormoneLevelsDataLayout Point11_ExpectedBudHormoneLevels = {
		.Apical = 1,
		.Axillary = 0,
		.AxillaryInhibition = 0,
		.Radical = 0,
		.Ethylene = 0,
		.Cykininin = 0,
	};

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const PV::FBudHormoneLevelsAttributeConstView BudHormoneLevelsAttribute = PV::FBudHormoneLevelsAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudHormoneLevelsAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", BudHormoneLevelsAttribute.Num() >= 12);

	UTEST_TRUE("Point0_ExpectedBudHormoneLevels",  BudHormoneLevelsAttribute[0].Array  == Point0_ExpectedBudHormoneLevels);
	UTEST_TRUE("Point5_ExpectedBudHormoneLevels",  BudHormoneLevelsAttribute[5].Array  == Point5_ExpectedBudHormoneLevels);
	UTEST_TRUE("Point6_ExpectedBudHormoneLevels",  BudHormoneLevelsAttribute[6].Array  == Point6_ExpectedBudHormoneLevels);
	UTEST_TRUE("Point9_ExpectedBudHormoneLevels",  BudHormoneLevelsAttribute[9].Array  == Point9_ExpectedBudHormoneLevels);
	UTEST_TRUE("Point11_ExpectedBudHormoneLevels", BudHormoneLevelsAttribute[11].Array == Point11_ExpectedBudHormoneLevels);

	return true;
}

PV_IMPORTER_TEST(ComputeBudLateralMeristem)
{
	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();
	
	const PV::FBudLateralMeristemAttributeConstView BudLateralMeristemAttribute = PV::FBudLateralMeristemAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudLateralMeristemAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", BudLateralMeristemAttribute.Num() >= 12);

	UTEST_TRUE("Point0_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[0].Davinci));
	UTEST_TRUE("Point1_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[1].Davinci));
	UTEST_TRUE("Point2_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[2].Davinci));
	UTEST_TRUE("Point3_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[3].Davinci));
	UTEST_TRUE("Point4_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[4].Davinci));
	UTEST_TRUE("Point7_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[7].Davinci));
	UTEST_TRUE("Point8_DavinciIsNotZero",  !FMath::IsNearlyZero(BudLateralMeristemAttribute[8].Davinci));
	UTEST_TRUE("Point10_DavinciIsNotZero", !FMath::IsNearlyZero(BudLateralMeristemAttribute[10].Davinci));

	UTEST_TRUE("Point5_DavinciIsZero",  FMath::IsNearlyZero(BudLateralMeristemAttribute[5].Davinci));
	UTEST_TRUE("Point6_DavinciIsZero",  FMath::IsNearlyZero(BudLateralMeristemAttribute[6].Davinci));
	UTEST_TRUE("Point9_DavinciIsZero",  FMath::IsNearlyZero(BudLateralMeristemAttribute[9].Davinci));
	UTEST_TRUE("Point11_DavinciIsZero", FMath::IsNearlyZero(BudLateralMeristemAttribute[11].Davinci));

	return true;
}

PV_IMPORTER_TEST(ComputeBudLightDetected)
{
	struct FBudLightDetectedDataLayout
	{
		float Availible;
		float Resource;
		float Branch;
		float Collision;

		bool operator==(const TArray<float>& Other) const
		{
			return Other.Num() == 4
				&& Other[0] == Availible
				&& Other[1] == Resource
				&& Other[2] == Branch
				&& Other[3] == Collision;
		}
	};

	FBudLightDetectedDataLayout ExpectedBudLightDetected = {
		.Availible = 1.0,
		.Resource = 1.0,
		.Branch = 1.0,
		.Collision = 0.0,
	};

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const PV::FBudLightDetectedAttributeConstView BudLightDetectedAttribute = PV::FBudLightDetectedAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudLightDetectedAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", BudLightDetectedAttribute.Num() >= 12);

	UTEST_TRUE("Point0_BudLightDetected",  BudLightDetectedAttribute[0].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point1_BudLightDetected",  BudLightDetectedAttribute[1].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point2_BudLightDetected",  BudLightDetectedAttribute[2].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point3_BudLightDetected",  BudLightDetectedAttribute[3].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point4_BudLightDetected",  BudLightDetectedAttribute[4].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point5_BudLightDetected",  BudLightDetectedAttribute[5].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point6_BudLightDetected",  BudLightDetectedAttribute[6].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point7_BudLightDetected",  BudLightDetectedAttribute[7].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point8_BudLightDetected",  BudLightDetectedAttribute[8].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point9_BudLightDetected",  BudLightDetectedAttribute[9].Array  == ExpectedBudLightDetected);
	UTEST_TRUE("Point10_BudLightDetected", BudLightDetectedAttribute[10].Array == ExpectedBudLightDetected);
	UTEST_TRUE("Point11_BudLightDetected", BudLightDetectedAttribute[11].Array == ExpectedBudLightDetected);

	return true;
}

PV_IMPORTER_TEST(ComputeBudDirections)
{
	const FVector3f ExpectedApical0 = (PVMockTree::Point1 - PVMockTree::Point0).GetSafeNormal();
	const FVector3f ExpectedApical1 = (PVMockTree::Point2 - PVMockTree::Point1).GetSafeNormal();
	const FVector3f ExpectedApical2 = (PVMockTree::Point3 - PVMockTree::Point2).GetSafeNormal();
	const FVector3f ExpectedApical3 = (PVMockTree::Point4 - PVMockTree::Point3).GetSafeNormal();
	const FVector3f ExpectedApical4 = (PVMockTree::Point5 - PVMockTree::Point4).GetSafeNormal();
	const FVector3f ExpectedApical5 = (PVMockTree::Point5 - PVMockTree::Point4).GetSafeNormal();
	const FVector3f ExpectedApical6 = (PVMockTree::Point6 - PVMockTree::Point3).GetSafeNormal();
	const FVector3f ExpectedApical7 = (PVMockTree::Point8 - PVMockTree::Point7).GetSafeNormal();
	const FVector3f ExpectedApical8 = (PVMockTree::Point9 - PVMockTree::Point8).GetSafeNormal();
	const FVector3f ExpectedApical9 = (PVMockTree::Point9 - PVMockTree::Point8).GetSafeNormal();
	const FVector3f ExpectedApical10 = (PVMockTree::Point11 - PVMockTree::Point10).GetSafeNormal();
	const FVector3f ExpectedApical11 = (PVMockTree::Point11 - PVMockTree::Point10).GetSafeNormal();

	const int32 ExpectedNumBudDirectionValues = 6;

	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection();

	const PV::FBudDirectionAttributeConstView BudDirectionAttribute = PV::FBudDirectionAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BudDirectionAttribute.IsValid());
	UTEST_TRUE("Has 12 elements", BudDirectionAttribute.Num() >= 12);

	UTEST_NEARLY_EQUAL("Point0_Apical", FVector(BudDirectionAttribute[0].Apical), FVector(ExpectedApical0), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point1_Apical", FVector(BudDirectionAttribute[1].Apical), FVector(ExpectedApical1), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point2_Apical", FVector(BudDirectionAttribute[2].Apical), FVector(ExpectedApical2), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point3_Apical", FVector(BudDirectionAttribute[3].Apical), FVector(ExpectedApical3), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point4_Apical", FVector(BudDirectionAttribute[4].Apical), FVector(ExpectedApical4), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point5_Apical", FVector(BudDirectionAttribute[5].Apical), FVector(ExpectedApical5), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point6_Apical", FVector(BudDirectionAttribute[6].Apical), FVector(ExpectedApical6), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point7_Apical", FVector(BudDirectionAttribute[7].Apical), FVector(ExpectedApical7), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point8_Apical", FVector(BudDirectionAttribute[8].Apical), FVector(ExpectedApical8), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point9_Apical", FVector(BudDirectionAttribute[9].Apical), FVector(ExpectedApical9), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point10_Apical", FVector(BudDirectionAttribute[10].Apical), FVector(ExpectedApical10), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point11_Apical", FVector(BudDirectionAttribute[11].Apical), FVector(ExpectedApical11), UE_KINDA_SMALL_NUMBER);

	// TODO: Test UpVector and Axillary

	return true;
}

PV_IMPORTER_TEST(SplitFusedPoints)
{
	const TSharedRef<FManagedArrayCollection> Collection = PVMockTreeCollection::CreateCollection(false);

	const bool bSplitFusedPointsResult = PV::ImportHelper::SplitFusedPoints(*Collection);
	UTEST_TRUE("SplitFusedPointsSucceeded", bSplitFusedPointsResult);

	PV::FPointPositionAttributeConstView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", PointPositionAttribute.IsValid());
	UTEST_TRUE("Has 15 elements", PointPositionAttribute.Num() == 15);

	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", PointLengthFromRootAttribute.IsValid());
	UTEST_TRUE("Has 15 elements", PointLengthFromRootAttribute.Num() == 15);

	const PV::FPointLengthFromSeedAttributeView PointLengthFromSeedAttribute = PV::FPointLengthFromSeedAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", PointLengthFromSeedAttribute.IsValid());
	UTEST_TRUE("Has 15 elements", PointLengthFromSeedAttribute.Num() == 15);

	const PV::FBranchPointsAttributeView BranchPointsAttribute = PV::FBranchPointsAttribute::FindAttribute(*Collection);
	UTEST_TRUE("HasAttribute", BranchPointsAttribute.IsValid());
	UTEST_TRUE("Has 4 elements", BranchPointsAttribute.Num() == 4);

	const int32 Branch0_OldRootPointIndex = 0;
	const int32 Branch1_OldRootPointIndex = 2;
	const int32 Branch2_OldRootPointIndex = 8;
	const int32 Branch3_OldRootPointIndex = 3;

	const int32 Branch0_NewRootPointIndex = BranchPointsAttribute[0][0];
	const int32 Branch1_NewRootPointIndex = BranchPointsAttribute[1][0];
	const int32 Branch2_NewRootPointIndex = BranchPointsAttribute[2][0];
	const int32 Branch3_NewRootPointIndex = BranchPointsAttribute[3][0];

	UTEST_TRUE("Branch0_HasSamePointIndex",  Branch0_NewRootPointIndex == Branch0_OldRootPointIndex);
	UTEST_TRUE("Branch1_HasUniqePointIndex", Branch1_NewRootPointIndex != Branch1_OldRootPointIndex && Branch1_NewRootPointIndex > 11);
	UTEST_TRUE("Branch2_HasUniqePointIndex", Branch2_NewRootPointIndex != Branch2_OldRootPointIndex && Branch2_NewRootPointIndex > 11);
	UTEST_TRUE("Branch3_HasUniqePointIndex", Branch3_NewRootPointIndex != Branch3_OldRootPointIndex && Branch3_NewRootPointIndex > 11);

	UTEST_EQUAL("Branch0_NewPointPositionIsSame", PointPositionAttribute[Branch0_NewRootPointIndex], PointPositionAttribute[Branch0_OldRootPointIndex]);
	UTEST_EQUAL("Branch1_NewPointPositionIsSame", PointPositionAttribute[Branch1_NewRootPointIndex], PointPositionAttribute[Branch1_OldRootPointIndex]);
	UTEST_EQUAL("Branch2_NewPointPositionIsSame", PointPositionAttribute[Branch2_NewRootPointIndex], PointPositionAttribute[Branch2_OldRootPointIndex]);
	UTEST_EQUAL("Branch3_NewPointPositionIsSame", PointPositionAttribute[Branch3_NewRootPointIndex], PointPositionAttribute[Branch3_OldRootPointIndex]);

	UTEST_EQUAL("Branch0_NewPointLengthFromRootIsSame", PointLengthFromRootAttribute[Branch0_NewRootPointIndex], PointLengthFromRootAttribute[Branch0_OldRootPointIndex]);
	UTEST_EQUAL("Branch1_NewPointLengthFromRootIsSame", PointLengthFromRootAttribute[Branch1_NewRootPointIndex], PointLengthFromRootAttribute[Branch1_OldRootPointIndex]);
	UTEST_EQUAL("Branch2_NewPointLengthFromRootIsSame", PointLengthFromRootAttribute[Branch2_NewRootPointIndex], PointLengthFromRootAttribute[Branch2_OldRootPointIndex]);
	UTEST_EQUAL("Branch3_NewPointLengthFromRootIsSame", PointLengthFromRootAttribute[Branch3_NewRootPointIndex], PointLengthFromRootAttribute[Branch3_OldRootPointIndex]);

	UTEST_EQUAL("Branch0_NewPointLengthFromSeedIsSame", PointLengthFromSeedAttribute[Branch0_NewRootPointIndex], PointLengthFromSeedAttribute[Branch0_OldRootPointIndex]);
	UTEST_EQUAL("Branch1_NewPointLengthFromSeedIsSame", PointLengthFromSeedAttribute[Branch1_NewRootPointIndex], PointLengthFromSeedAttribute[Branch1_OldRootPointIndex]);
	UTEST_EQUAL("Branch2_NewPointLengthFromSeedIsSame", PointLengthFromSeedAttribute[Branch2_NewRootPointIndex], PointLengthFromSeedAttribute[Branch2_OldRootPointIndex]);
	UTEST_EQUAL("Branch3_NewPointLengthFromSeedIsSame", PointLengthFromSeedAttribute[Branch3_NewRootPointIndex], PointLengthFromSeedAttribute[Branch3_OldRootPointIndex]);

	return true;
}

PV_IMPORTER_TEST(FindRootBranch)
{
	const TArray<TArray<int32>>& Branches = PVMockTree::BranchPointIndices;
	const int32 RootBranchIndex = PV::ImportHelper::FindRootBranch(PVMockTree::Points, Branches);

	UTEST_NOT_EQUAL("ValidRootBranch", RootBranchIndex, int32(INDEX_NONE));

	const TArray<int32> RootBranchIndices = Branches[RootBranchIndex];
	const FVector3f RootVertex = PVMockTree::Points[RootBranchIndices[0]];

	UTEST_NEARLY_EQUAL("CorrectRootBranchLocation", FVector(RootVertex), FVector::ZeroVector, UE_KINDA_SMALL_NUMBER);

	return true;
}

PV_IMPORTER_TEST(EstimateBranchHierarchy)
{
	// Test standard MockTree
	{
		TArray<TArray<int32>> Branches = {
			PVMockTree::Branch0_PointIndices,
			PVMockTree::Branch1_PointIndices,
			PVMockTree::Branch2_PointIndices,
			PVMockTree::Branch3_PointIndices
		};

		TArray<int32> ExpectedBranchHierarchy = { -1, 0, 1, 0 };

		// Naive testing of hierarchy
		{
			const int32 RootBranchIndex = PV::ImportHelper::FindRootBranch(PVMockTree::Points, Branches);
			const TArray<int32> BranchHierarchy = PV::ImportHelper::EstimateBranchHierarchy(PVMockTree::Points, Branches, RootBranchIndex);

			UTEST_EQUAL("CorrectNrOfBranches", BranchHierarchy.Num(), ExpectedBranchHierarchy.Num());
			for (int32 i = 0; i < Branches.Num(); ++i)
			{
				UTEST_EQUAL(FString::Printf(TEXT("Branch%d_CorrectParent"), i), BranchHierarchy[i], ExpectedBranchHierarchy[i]);
			}
		}

		// Test with branch list reversed
		{
			Algo::Reverse(Branches);
			Algo::Reverse(ExpectedBranchHierarchy);
			for (int32& Hierarchy : ExpectedBranchHierarchy)
			{
				if (Hierarchy != -1)
				{
					Hierarchy = Branches.Num() - 1 - Hierarchy;
				}
			}

			const int32 RootBranchIndex = PV::ImportHelper::FindRootBranch(PVMockTree::Points, Branches);
			const TArray<int32> BranchHierarchy = PV::ImportHelper::EstimateBranchHierarchy(PVMockTree::Points, Branches, RootBranchIndex);
			
			UTEST_EQUAL("CorrectNrOfBranches_Reverse", BranchHierarchy.Num(), ExpectedBranchHierarchy.Num());
			for (int32 i = 0; i < Branches.Num(); ++i)
			{
				UTEST_EQUAL(FString::Printf(TEXT("Branch%d_CorrectParent_Reverse"), i), BranchHierarchy[i], ExpectedBranchHierarchy[i]);
			}
		}
	}

	// Add additional branches to MockTree and ensure hierarchy stays correct
	{
		// Add a few branches starting from the same point as another as we want to make sure the algorithm can handle multiple 
		// branches being at the same distance from the start point of another.
		TArray<FVector3f> PointsCpy = PVMockTree::Points;
		const int32 Point2_1_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(-10, 0, 0));
		const int32 Point2_2_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(10, 0, 0));
		const int32 Point2_3_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(-10, 10, 0));
		const int32 Point2_4_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(10, 10, 0));
		const int32 Point2_5_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(-10, 10, -10));
		const int32 Point2_6_Index = PointsCpy.Add(PVMockTree::Point2 + FVector3f(10, 8, 1));

		const int32 Point8_1_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(10, 0, 0));
		const int32 Point8_2_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(-10, 0, 0));
		const int32 Point8_3_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(10, 10, 0));
		const int32 Point8_4_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(-10, 10, 0));
		const int32 Point8_5_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(10, 10, 10));
		const int32 Point8_6_Index = PointsCpy.Add(PVMockTree::Point8 + FVector3f(-10, 10, 10));

		const int32 Point3_0_Index = PointsCpy.Add(PVMockTree::Point3 + FVector3f(10, 0, 0));
		const int32 Point3_1_Index = PointsCpy.Add(PVMockTree::Point3 + FVector3f(-10, 0, 0));

		TArray<TArray<int32>> Branches = {
			PVMockTree::Branch0_PointIndices,
			PVMockTree::Branch1_PointIndices,
			PVMockTree::Branch2_PointIndices,
			PVMockTree::Branch3_PointIndices,
			{ 2, Point2_1_Index },
			{ 2, Point2_2_Index },
			{ 2, Point2_3_Index },
			{ 2, Point2_4_Index },
			{ 2, Point2_5_Index },
			{ 2, Point2_6_Index },

			{ 8, Point8_1_Index },
			{ 8, Point8_2_Index },
			{ 8, Point8_3_Index },
			{ 8, Point8_4_Index },
			{ 8, Point8_5_Index },
			{ 8, Point8_6_Index },

			{ 3, Point3_0_Index },
			{ 3, Point3_1_Index },
		};

		TArray<int32> ExpectedBranchHierarchy = { 
			-1, 0, 1, 0, 
			0, 0, 0, 0, 0, 0,
			1, 1, 1, 1, 1, 1,
			0, 0
		};

		// Naive testing of hierarchy
		{
			const int32 RootBranchIndex = PV::ImportHelper::FindRootBranch(PointsCpy, Branches);
			const TArray<int32> BranchHierarchy = PV::ImportHelper::EstimateBranchHierarchy(PointsCpy, Branches, RootBranchIndex);

			UTEST_EQUAL("CorrectNrOfBranches", BranchHierarchy.Num(), ExpectedBranchHierarchy.Num());
			for (int32 i = 0; i < Branches.Num(); ++i)
			{
				UTEST_EQUAL(FString::Printf(TEXT("Branch%d_CorrectParent"), i), BranchHierarchy[i], ExpectedBranchHierarchy[i]);
			}
		}

		// Test with branch list reversed
		{
			Algo::Reverse(Branches);
			Algo::Reverse(ExpectedBranchHierarchy);
			for (int32& Hierarchy : ExpectedBranchHierarchy)
			{
				if (Hierarchy != -1)
				{
					Hierarchy = Branches.Num() - 1 - Hierarchy;
				}
			}

			const int32 RootBranchIndex = PV::ImportHelper::FindRootBranch(PointsCpy, Branches);
			const TArray<int32> BranchHierarchy = PV::ImportHelper::EstimateBranchHierarchy(PointsCpy, Branches, RootBranchIndex);

			UTEST_EQUAL("CorrectNrOfBranches_Reverse", BranchHierarchy.Num(), ExpectedBranchHierarchy.Num());
			for (int32 i = 0; i < Branches.Num(); ++i)
			{
				UTEST_EQUAL(FString::Printf(TEXT("Branch%d_CorrectParent_Reverse"), i), BranchHierarchy[i], ExpectedBranchHierarchy[i]);
			}
		}
	}

	return true;
}

PV_IMPORTER_TEST(CreateBranchHierarchyFromEdges)
{
	FPVBranchHierarchyDescription ExpectedBranchHierarchy;
	ExpectedBranchHierarchy.RootBranchIndex = 0;
	ExpectedBranchHierarchy.Points = PVMockTree::Points;

	FPVBranchDescription& B0 = ExpectedBranchHierarchy.Branches.AddDefaulted_GetRef();
	B0.BranchIndex = 0;
	B0.PointIndices = PVMockTree::Branch0_PointIndices;
	B0.ParentBranchIndex = -1;
	B0.ChildBranchIndices = { 1, 3 };

	FPVBranchDescription& B1 = ExpectedBranchHierarchy.Branches.AddDefaulted_GetRef();
	B1.BranchIndex = 1;
	B1.PointIndices = PVMockTree::Branch1_PointIndices;
	B1.ParentBranchIndex = 0;
	B1.ChildBranchIndices = { 2 };

	FPVBranchDescription& B2 = ExpectedBranchHierarchy.Branches.AddDefaulted_GetRef();
	B2.BranchIndex = 2;
	B2.PointIndices = PVMockTree::Branch2_PointIndices;
	B2.ParentBranchIndex = 1;
	B2.ChildBranchIndices = { };

	FPVBranchDescription& B3 = ExpectedBranchHierarchy.Branches.AddDefaulted_GetRef();
	B3.BranchIndex = 3;
	B3.PointIndices = PVMockTree::Branch3_PointIndices;
	B3.ParentBranchIndex = 0;
	B3.ChildBranchIndices = { };

	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();

	UTEST_EQUAL("CorrectRootIndex", BranchHierarchy.RootBranchIndex, ExpectedBranchHierarchy.RootBranchIndex);
	UTEST_EQUAL("CorrectNrOfBranches", BranchHierarchy.Branches.Num(), ExpectedBranchHierarchy.Branches.Num());

	for (int32 i = 0; i < BranchHierarchy.Branches.Num(); ++i)
	{
		const FPVBranchDescription& Branch = BranchHierarchy.Branches[i];
		const FPVBranchDescription* ExpectedBranchPtr = ExpectedBranchHierarchy.Branches.FindByPredicate([&](const FPVBranchDescription& InBranch) { return InBranch.BranchIndex == Branch.BranchIndex; });

		UTEST_NOT_NULL("ContainsBranchIndex", ExpectedBranchPtr);

		const FPVBranchDescription& ExpectedBranch = *ExpectedBranchPtr;

		const FString BranchName = FString::Printf(TEXT("Branch%d: "), i);

		UTEST_EQUAL(BranchName + "_CorrectBranchIndex", Branch.BranchIndex, ExpectedBranch.BranchIndex);
		UTEST_EQUAL(BranchName + "_CorrectParent", Branch.ParentBranchIndex, ExpectedBranch.ParentBranchIndex);
		UTEST_EQUAL(BranchName + "_CorrectNrOfChildren", Branch.ChildBranchIndices.Num(), ExpectedBranch.ChildBranchIndices.Num());
		UTEST_EQUAL(BranchName + "_CorrectNrOfPoints", Branch.PointIndices.Num(), ExpectedBranch.PointIndices.Num());

		for (int32 j = 0; j < Branch.PointIndices.Num(); ++j)
		{
			const int32 PointIndex = Branch.PointIndices[j];
			const int32 ExpectedPointIndex = ExpectedBranch.PointIndices[j];
			UTEST_EQUAL(BranchName + FString::Printf(TEXT("_CorrectPointIndex %d"), j), PointIndex, ExpectedPointIndex);

			const FVector Point = FVector(BranchHierarchy.Points[PointIndex]);
			const FVector ExpectedPoint = FVector(ExpectedBranchHierarchy.Points[ExpectedPointIndex]);
			UTEST_NEARLY_EQUAL(BranchName + FString::Printf(TEXT("_CorrectPoint %d"), j), Point, ExpectedPoint, UE_KINDA_SMALL_NUMBER);
		}

		for (int32 j = 0; j < Branch.ChildBranchIndices.Num(); ++j)
		{
			UTEST_TRUE(BranchName + FString::Printf(TEXT("_CorrectChildIndex %d"), j), ExpectedBranch.ChildBranchIndices.Contains(Branch.ChildBranchIndices[j]));
		}
	}

	return true;
}

#endif