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
#include "Facades/PVPointFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"

#define PV_IMPORTER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Importer, TestName)

namespace PVMockTree
{
	FPVBranchHierarchyDescription CreateBranchHierarchyDescription()
	{
		return PV::Import::Helper::CreateBranchHierarchyFromPoints(PVMockTree::Points, PVMockTree::PointsRadii, PVMockTree::BranchPointIndices);
	}
}

PV_IMPORTER_TEST(FillGrowthDataFromBranchHierarchyDescription)
{
	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();

	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection ExpectedCollection;
	PV::Import::Helper::CreateEmptyGrowthData(ExpectedCollection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);

	PV::Facades::FPointFacade ExpectedPointFacade(ExpectedCollection);
	PV::Facades::FBranchFacade ExpectedBranchFacade(ExpectedCollection);
	
	// Init ExpectedPointFacade
	{
		TManagedArray<FVector3f>& ExpectedPositions = ExpectedPointFacade.ModifyPositions();

		ExpectedPositions[0] = PVMockTree::Point0;
		ExpectedPositions[1] = PVMockTree::Point1;
		ExpectedPositions[2] = PVMockTree::Point2;
		ExpectedPositions[3] = PVMockTree::Point3;
		ExpectedPositions[4] = PVMockTree::Point4;
		ExpectedPositions[5] = PVMockTree::Point5;
		ExpectedPositions[6] = PVMockTree::Point6;
		ExpectedPositions[7] = PVMockTree::Point7;
		ExpectedPositions[8] = PVMockTree::Point8;
		ExpectedPositions[9] = PVMockTree::Point9;
		ExpectedPositions[10] = PVMockTree::Point10;
		ExpectedPositions[11] = PVMockTree::Point11;
	}

	// Init ExpectedBranchFacade
	{
		ExpectedBranchFacade.SetPoints(0, PVMockTree::Branch0_PointIndices);
		ExpectedBranchFacade.SetPoints(1, PVMockTree::Branch1_PointIndices);
		ExpectedBranchFacade.SetPoints(2, PVMockTree::Branch2_PointIndices);
		ExpectedBranchFacade.SetPoints(3, PVMockTree::Branch3_PointIndices);

		ExpectedBranchFacade.SetParentBranchNumber(0, 0);
		ExpectedBranchFacade.SetParentBranchNumber(1, PVMockTree::Branch0_BranchNumber);
		ExpectedBranchFacade.SetParentBranchNumber(2, PVMockTree::Branch1_BranchNumber);
		ExpectedBranchFacade.SetParentBranchNumber(3, PVMockTree::Branch0_BranchNumber);

		ExpectedBranchFacade.SetParents(0, { });
		ExpectedBranchFacade.SetParents(1, { PVMockTree::Branch0_BranchNumber });
		ExpectedBranchFacade.SetParents(2, { PVMockTree::Branch0_BranchNumber, PVMockTree::Branch1_BranchNumber });
		ExpectedBranchFacade.SetParents(3, { PVMockTree::Branch0_BranchNumber });

		ExpectedBranchFacade.SetChildren(0, { PVMockTree::Branch1_BranchNumber, PVMockTree::Branch3_BranchNumber });
		ExpectedBranchFacade.SetChildren(1, { PVMockTree::Branch2_BranchNumber });
		ExpectedBranchFacade.SetChildren(2, { });
		ExpectedBranchFacade.SetChildren(3, { });
	}

	FManagedArrayCollection ActualCollection;
	PV::Import::Helper::CreateEmptyGrowthData(ActualCollection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);

	UTEST_EQUAL("CorrectNrOfPointsInGroup", ActualCollection.NumElements(PV::GroupNames::PointGroup), NumBranchPoints);
	UTEST_EQUAL("CorrectNrOfBranchesInGroup", ActualCollection.NumElements(PV::GroupNames::BranchGroup), NumBranches);

	PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(ActualCollection, { BranchHierarchy });

	const PV::Facades::FPointFacade ActualPointFacade(ActualCollection);
	const PV::Facades::FBranchFacade ActualBranchFacade(ActualCollection);

	// Validate that the points are correctly indexed and in the correct location
	UTEST_TRUE("PointPosition0", ActualPointFacade.GetPosition(0).Equals(ExpectedPointFacade.GetPosition(0)));
	UTEST_TRUE("PointPosition1", ActualPointFacade.GetPosition(1).Equals(ExpectedPointFacade.GetPosition(1)));
	UTEST_TRUE("PointPosition2", ActualPointFacade.GetPosition(2).Equals(ExpectedPointFacade.GetPosition(2)));
	UTEST_TRUE("PointPosition3", ActualPointFacade.GetPosition(3).Equals(ExpectedPointFacade.GetPosition(3)));
	UTEST_TRUE("PointPosition4", ActualPointFacade.GetPosition(4).Equals(ExpectedPointFacade.GetPosition(4)));
	UTEST_TRUE("PointPosition5", ActualPointFacade.GetPosition(5).Equals(ExpectedPointFacade.GetPosition(5)));
	UTEST_TRUE("PointPosition6", ActualPointFacade.GetPosition(6).Equals(ExpectedPointFacade.GetPosition(6)));
	UTEST_TRUE("PointPosition7", ActualPointFacade.GetPosition(7).Equals(ExpectedPointFacade.GetPosition(7)));
	UTEST_TRUE("PointPosition8", ActualPointFacade.GetPosition(8).Equals(ExpectedPointFacade.GetPosition(8)));
	UTEST_TRUE("PointPosition9", ActualPointFacade.GetPosition(9).Equals(ExpectedPointFacade.GetPosition(9)));
	UTEST_TRUE("PointPosition10", ActualPointFacade.GetPosition(10).Equals(ExpectedPointFacade.GetPosition(10)));
	UTEST_TRUE("PointPosition11", ActualPointFacade.GetPosition(11).Equals(ExpectedPointFacade.GetPosition(11)));

	// Validate that the branch point indices are correct
	UTEST_EQUAL("BranchPoints0", ActualBranchFacade.GetPoints(0), ExpectedBranchFacade.GetPoints(0));
	UTEST_EQUAL("BranchPoints1", ActualBranchFacade.GetPoints(1), ExpectedBranchFacade.GetPoints(1));
	UTEST_EQUAL("BranchPoints2", ActualBranchFacade.GetPoints(2), ExpectedBranchFacade.GetPoints(2));
	UTEST_EQUAL("BranchPoints3", ActualBranchFacade.GetPoints(3), ExpectedBranchFacade.GetPoints(3));

	// Validate that the branch parents are correct
	UTEST_EQUAL("ParentBranchNumber0", ActualBranchFacade.GetParentBranchNumber(0), ExpectedBranchFacade.GetParentBranchNumber(0));
	UTEST_EQUAL("ParentBranchNumber1", ActualBranchFacade.GetParentBranchNumber(1), ExpectedBranchFacade.GetParentBranchNumber(1));
	UTEST_EQUAL("ParentBranchNumber2", ActualBranchFacade.GetParentBranchNumber(2), ExpectedBranchFacade.GetParentBranchNumber(2));
	UTEST_EQUAL("ParentBranchNumber3", ActualBranchFacade.GetParentBranchNumber(3), ExpectedBranchFacade.GetParentBranchNumber(3));
	UTEST_EQUAL("BranchParents0", ActualBranchFacade.GetParents(0), ExpectedBranchFacade.GetParents(0));
	UTEST_EQUAL("BranchParents1", ActualBranchFacade.GetParents(1), ExpectedBranchFacade.GetParents(1));
	UTEST_EQUAL("BranchParents2", ActualBranchFacade.GetParents(2), ExpectedBranchFacade.GetParents(2));
	UTEST_EQUAL("BranchParents3", ActualBranchFacade.GetParents(3), ExpectedBranchFacade.GetParents(3));

	return true;
}

PV_IMPORTER_TEST(ComputeLengthFromRoot)
{
	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();

	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection Collection;
	PV::Import::Helper::CreateEmptyGrowthData(Collection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);
	PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(Collection, { BranchHierarchy });

	PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FBranchFacade BranchFacade(Collection);
	const PV::Facades::FPlantFacade PlantFacade(Collection);
	PV::Import::Helper::ComputeLengthFromRoot(PointFacade, BranchFacade, PlantFacade);

	UTEST_NEARLY_EQUAL("Point0_LengthFromRoot", PointFacade.GetLengthFromRoot(0), PVMockTree::Point0_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point1_LengthFromRoot", PointFacade.GetLengthFromRoot(1), PVMockTree::Point1_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point2_LengthFromRoot", PointFacade.GetLengthFromRoot(2), PVMockTree::Point2_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point3_LengthFromRoot", PointFacade.GetLengthFromRoot(3), PVMockTree::Point3_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point4_LengthFromRoot", PointFacade.GetLengthFromRoot(4), PVMockTree::Point4_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point5_LengthFromRoot", PointFacade.GetLengthFromRoot(5), PVMockTree::Point5_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point6_LengthFromRoot", PointFacade.GetLengthFromRoot(6), PVMockTree::Point6_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point7_LengthFromRoot", PointFacade.GetLengthFromRoot(7), PVMockTree::Point7_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point8_LengthFromRoot", PointFacade.GetLengthFromRoot(8), PVMockTree::Point8_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point9_LengthFromRoot", PointFacade.GetLengthFromRoot(9), PVMockTree::Point9_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point10_LengthFromRoot", PointFacade.GetLengthFromRoot(10), PVMockTree::Point10_LengthFromRoot, 0.01f);
	UTEST_NEARLY_EQUAL("Point11_LengthFromRoot", PointFacade.GetLengthFromRoot(11), PVMockTree::Point11_LengthFromRoot, 0.01f);

	return true;
}

PV_IMPORTER_TEST(ComputeBudDevelopment)
{
	struct FBudDevelopmentDataLayout
	{
		int32 Generatation;
		int32 Age;
		int32 Branch_Age;
		int32 AgeSenescence;
		int32 Light_Senescence;
		int32 Relative_Age;
	};

	const FBudDevelopmentDataLayout Point0_ExpectedBudDevelopment = {
		.Generatation = 1, 
		.Age = 1,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 1
	};
	const FBudDevelopmentDataLayout Point1_ExpectedBudDevelopment = {
		.Generatation = 1,
		.Age = 2,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 2
	};
	const FBudDevelopmentDataLayout Point2_ExpectedBudDevelopment = {
		.Generatation = 1,
		.Age = 3,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 3
	};
	const FBudDevelopmentDataLayout Point3_ExpectedBudDevelopment = {
		.Generatation = 1,
		.Age = 4,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 4
	};
	const FBudDevelopmentDataLayout Point4_ExpectedBudDevelopment = {
		.Generatation = 1,
		.Age = 5,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 5
	};
	const FBudDevelopmentDataLayout Point5_ExpectedBudDevelopment = {
		.Generatation = 1,
		.Age = 6,
		.Branch_Age = 1,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 6
	};
	const FBudDevelopmentDataLayout Point6_ExpectedBudDevelopment = {
		.Generatation = 2,
		.Age = 5,
		.Branch_Age = 4,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 5
	};
	const FBudDevelopmentDataLayout Point7_ExpectedBudDevelopment = {
		.Generatation = 2,
		.Age = 4,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 4
	};
	const FBudDevelopmentDataLayout Point8_ExpectedBudDevelopment = {
		.Generatation = 2,
		.Age = 5,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 5
	};
	const FBudDevelopmentDataLayout Point9_ExpectedBudDevelopment = {
		.Generatation = 2,
		.Age = 6,
		.Branch_Age = 3,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 6
	};
	const FBudDevelopmentDataLayout Point10_ExpectedBudDevelopment = {
		.Generatation = 3,
		.Age = 6,
		.Branch_Age = 5,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 6
	};
	const FBudDevelopmentDataLayout Point11_ExpectedBudDevelopment = {
		.Generatation = 3,
		.Age = 7,
		.Branch_Age = 5,
		.AgeSenescence = 0,
		.Light_Senescence = 0,
		.Relative_Age = 7
	};

	const int32 ExpectedNumBudDevelopmentValues = 6;

	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();
	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection Collection;
	PV::Import::Helper::CreateEmptyGrowthData(Collection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);
	PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(Collection, { BranchHierarchy });

	PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FBranchFacade BranchFacade(Collection);
	const PV::Facades::FPlantFacade PlantFacade(Collection);
	PV::Import::Helper::ComputeBudDevelopment(PointFacade, BranchFacade, PlantFacade);

	UTEST_TRUE("Point0_BudDevelopment_Num", PointFacade.GetBudDevelopment(0).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point1_BudDevelopment_Num", PointFacade.GetBudDevelopment(1).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point2_BudDevelopment_Num", PointFacade.GetBudDevelopment(2).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point3_BudDevelopment_Num", PointFacade.GetBudDevelopment(3).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point4_BudDevelopment_Num", PointFacade.GetBudDevelopment(4).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point5_BudDevelopment_Num", PointFacade.GetBudDevelopment(5).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point6_BudDevelopment_Num", PointFacade.GetBudDevelopment(6).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point7_BudDevelopment_Num", PointFacade.GetBudDevelopment(7).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point8_BudDevelopment_Num", PointFacade.GetBudDevelopment(8).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point9_BudDevelopment_Num", PointFacade.GetBudDevelopment(9).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point10_BudDevelopment_Num", PointFacade.GetBudDevelopment(10).Num() == ExpectedNumBudDevelopmentValues);
	UTEST_TRUE("Point11_BudDevelopment_Num", PointFacade.GetBudDevelopment(11).Num() == ExpectedNumBudDevelopmentValues);

	UTEST_TRUE(
		"Point0_BudDevelopment", 
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(0).GetData(), (void*)&Point0_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point1_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(1).GetData(), (void*)&Point1_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point2_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(2).GetData(), (void*)&Point2_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point3_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(3).GetData(), (void*)&Point3_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point4_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(4).GetData(), (void*)&Point4_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point5_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(5).GetData(), (void*)&Point5_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point6_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(6).GetData(), (void*)&Point6_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point7_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(7).GetData(), (void*)&Point7_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point8_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(8).GetData(), (void*)&Point8_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point9_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(9).GetData(), (void*)&Point9_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);
	UTEST_TRUE(
		"Point10_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(10).GetData(), (void*)&Point10_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);

	UTEST_TRUE(
		"Point11_BudDevelopment",
		FMemory::Memcmp((void*)PointFacade.GetBudDevelopment(11).GetData(), (void*)&Point11_ExpectedBudDevelopment, ExpectedNumBudDevelopmentValues * sizeof(int32)) == 0
	);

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

	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();
	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection Collection;
	PV::Import::Helper::CreateEmptyGrowthData(Collection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);
	PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(Collection, { BranchHierarchy });

	PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FBranchFacade BranchFacade(Collection);
	const PV::Facades::FPlantFacade PlantFacade(Collection);
	PV::Import::Helper::ComputeBudDirections(PointFacade, BranchFacade, PlantFacade);

	UTEST_TRUE("Point0_BudDirections_Num", PointFacade.GetBudDirection(0).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point1_BudDirections_Num", PointFacade.GetBudDirection(1).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point2_BudDirections_Num", PointFacade.GetBudDirection(2).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point3_BudDirections_Num", PointFacade.GetBudDirection(3).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point4_BudDirections_Num", PointFacade.GetBudDirection(4).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point5_BudDirections_Num", PointFacade.GetBudDirection(5).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point6_BudDirections_Num", PointFacade.GetBudDirection(6).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point7_BudDirections_Num", PointFacade.GetBudDirection(7).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point8_BudDirections_Num", PointFacade.GetBudDirection(8).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point9_BudDirections_Num", PointFacade.GetBudDirection(9).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point10_BudDirections_Num", PointFacade.GetBudDirection(10).Num() == ExpectedNumBudDirectionValues);
	UTEST_TRUE("Point11_BudDirections_Num", PointFacade.GetBudDirection(11).Num() == ExpectedNumBudDirectionValues);

	UTEST_NEARLY_EQUAL("Point0_Apical", FVector(PointFacade.GetBudDirection(0)[0]), FVector(ExpectedApical0), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point1_Apical", FVector(PointFacade.GetBudDirection(1)[0]), FVector(ExpectedApical1), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point2_Apical", FVector(PointFacade.GetBudDirection(2)[0]), FVector(ExpectedApical2), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point3_Apical", FVector(PointFacade.GetBudDirection(3)[0]), FVector(ExpectedApical3), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point4_Apical", FVector(PointFacade.GetBudDirection(4)[0]), FVector(ExpectedApical4), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point5_Apical", FVector(PointFacade.GetBudDirection(5)[0]), FVector(ExpectedApical5), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point6_Apical", FVector(PointFacade.GetBudDirection(6)[0]), FVector(ExpectedApical6), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point7_Apical", FVector(PointFacade.GetBudDirection(7)[0]), FVector(ExpectedApical7), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point8_Apical", FVector(PointFacade.GetBudDirection(8)[0]), FVector(ExpectedApical8), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point9_Apical", FVector(PointFacade.GetBudDirection(9)[0]), FVector(ExpectedApical9), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point10_Apical", FVector(PointFacade.GetBudDirection(10)[0]), FVector(ExpectedApical10), UE_KINDA_SMALL_NUMBER);
	UTEST_NEARLY_EQUAL("Point11_Apical", FVector(PointFacade.GetBudDirection(11)[0]), FVector(ExpectedApical11), UE_KINDA_SMALL_NUMBER);

	// TODO: Test UpVector and Axillary

	return true;
}

PV_IMPORTER_TEST(SplitFusedPoints)
{
	const FPVBranchHierarchyDescription BranchHierarchy = PVMockTree::CreateBranchHierarchyDescription();
	const int32 NumBranchPoints = BranchHierarchy.GetNumBranchPoints();
	const int32 NumFoliagePoints = 0;
	const int32 NumBranches = BranchHierarchy.GetNumBranches();
	const int32 NumFoliageMeshes = 0;

	FManagedArrayCollection Collection;
	PV::Import::Helper::CreateEmptyGrowthData(Collection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);
	PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(Collection, { BranchHierarchy });

	PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FBranchFacade BranchFacade(Collection);
	const PV::Facades::FPlantFacade PlantFacade(Collection);
	PV::Import::Helper::ComputeBudDirections(PointFacade, BranchFacade, PlantFacade);
	PV::Import::Helper::ComputeLengthFromRoot(PointFacade, BranchFacade, PlantFacade);
	PV::Import::Helper::ComputeBudDevelopment(PointFacade, BranchFacade, PlantFacade);
	PV::Import::Helper::ComputeBudDirections(PointFacade, BranchFacade, PlantFacade);

	const bool bSplitFusedPointsResult = PV::Import::Helper::SplitFusedPoints(Collection);
	UTEST_TRUE("SplitFusedPointsSucceeded", bSplitFusedPointsResult);

	const int32 Branch0_OldRootPointIndex = 0;
	const int32 Branch1_OldRootPointIndex = 2;
	const int32 Branch2_OldRootPointIndex = 8;
	const int32 Branch3_OldRootPointIndex = 3;

	const int32 Branch0_NewRootPointIndex = BranchFacade.GetPoints(0)[0];
	const int32 Branch1_NewRootPointIndex = BranchFacade.GetPoints(1)[0];
	const int32 Branch2_NewRootPointIndex = BranchFacade.GetPoints(2)[0];
	const int32 Branch3_NewRootPointIndex = BranchFacade.GetPoints(3)[0];

	UTEST_TRUE("Branch0_HasSamePointIndex",  Branch0_NewRootPointIndex == Branch0_OldRootPointIndex);
	UTEST_TRUE("Branch1_HasUniqePointIndex", Branch1_NewRootPointIndex != Branch1_OldRootPointIndex && Branch1_NewRootPointIndex > 11);
	UTEST_TRUE("Branch2_HasUniqePointIndex", Branch2_NewRootPointIndex != Branch2_OldRootPointIndex && Branch2_NewRootPointIndex > 11);
	UTEST_TRUE("Branch3_HasUniqePointIndex", Branch3_NewRootPointIndex != Branch3_OldRootPointIndex && Branch3_NewRootPointIndex > 11);

	UTEST_EQUAL("Branch0_NewPointPositionIsSame", PointFacade.GetPosition(Branch0_NewRootPointIndex), PointFacade.GetPosition(Branch0_OldRootPointIndex));
	UTEST_EQUAL("Branch1_NewPointPositionIsSame", PointFacade.GetPosition(Branch1_NewRootPointIndex), PointFacade.GetPosition(Branch1_OldRootPointIndex));
	UTEST_EQUAL("Branch2_NewPointPositionIsSame", PointFacade.GetPosition(Branch2_NewRootPointIndex), PointFacade.GetPosition(Branch2_OldRootPointIndex));
	UTEST_EQUAL("Branch3_NewPointPositionIsSame", PointFacade.GetPosition(Branch3_NewRootPointIndex), PointFacade.GetPosition(Branch3_OldRootPointIndex));

	UTEST_EQUAL("Branch0_NewPointLengthFromRootIsSame", PointFacade.GetLengthFromRoot(Branch0_NewRootPointIndex), PointFacade.GetLengthFromRoot(Branch0_OldRootPointIndex));
	UTEST_EQUAL("Branch1_NewPointLengthFromRootIsSame", PointFacade.GetLengthFromRoot(Branch1_NewRootPointIndex), PointFacade.GetLengthFromRoot(Branch1_OldRootPointIndex));
	UTEST_EQUAL("Branch2_NewPointLengthFromRootIsSame", PointFacade.GetLengthFromRoot(Branch2_NewRootPointIndex), PointFacade.GetLengthFromRoot(Branch2_OldRootPointIndex));
	UTEST_EQUAL("Branch3_NewPointLengthFromRootIsSame", PointFacade.GetLengthFromRoot(Branch3_NewRootPointIndex), PointFacade.GetLengthFromRoot(Branch3_OldRootPointIndex));

	UTEST_EQUAL("Branch0_NewPointLengthFromSeedIsSame", PointFacade.GetLengthFromSeed(Branch0_NewRootPointIndex), PointFacade.GetLengthFromSeed(Branch0_OldRootPointIndex));
	UTEST_EQUAL("Branch1_NewPointLengthFromSeedIsSame", PointFacade.GetLengthFromSeed(Branch1_NewRootPointIndex), PointFacade.GetLengthFromSeed(Branch1_OldRootPointIndex));
	UTEST_EQUAL("Branch2_NewPointLengthFromSeedIsSame", PointFacade.GetLengthFromSeed(Branch2_NewRootPointIndex), PointFacade.GetLengthFromSeed(Branch2_OldRootPointIndex));
	UTEST_EQUAL("Branch3_NewPointLengthFromSeedIsSame", PointFacade.GetLengthFromSeed(Branch3_NewRootPointIndex), PointFacade.GetLengthFromSeed(Branch3_OldRootPointIndex));

	return true;
}

PV_IMPORTER_TEST(FindRootBranch)
{
	const TArray<TArray<int32>>& Branches = PVMockTree::BranchPointIndices;
	const int32 RootBranchIndex = PV::Import::Helper::FindRootBranch(PVMockTree::Points, Branches);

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
			const int32 RootBranchIndex = PV::Import::Helper::FindRootBranch(PVMockTree::Points, Branches);
			const TArray<int32> BranchHierarchy = PV::Import::Helper::EstimateBranchHierarchy(PVMockTree::Points, Branches, RootBranchIndex);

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

			const int32 RootBranchIndex = PV::Import::Helper::FindRootBranch(PVMockTree::Points, Branches);
			const TArray<int32> BranchHierarchy = PV::Import::Helper::EstimateBranchHierarchy(PVMockTree::Points, Branches, RootBranchIndex);
			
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
			const int32 RootBranchIndex = PV::Import::Helper::FindRootBranch(PointsCpy, Branches);
			const TArray<int32> BranchHierarchy = PV::Import::Helper::EstimateBranchHierarchy(PointsCpy, Branches, RootBranchIndex);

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

			const int32 RootBranchIndex = PV::Import::Helper::FindRootBranch(PointsCpy, Branches);
			const TArray<int32> BranchHierarchy = PV::Import::Helper::EstimateBranchHierarchy(PointsCpy, Branches, RootBranchIndex);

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