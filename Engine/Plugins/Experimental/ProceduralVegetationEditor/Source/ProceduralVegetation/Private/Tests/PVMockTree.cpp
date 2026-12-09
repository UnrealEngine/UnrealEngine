// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/PVMockTree.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVImportHelpers.h"

#include "Utils/PVAttributes.h"

const TCHAR* PVMockTreeCollection::CompareResultToString(PVMockTreeCollection::CompareResult InValue)
{
	switch (InValue)
	{
	case CompareResult::Success:
		return TEXT("Success");
	case CompareResult::InvalidCollection:
		return TEXT("InvalidCollection");
	case CompareResult::MismatchNrOfPoints:
		return TEXT("MismatchNrOfPoints");
	case CompareResult::MismatchNrOfBranches:
		return TEXT("MismatchNrOfBranches");
	case CompareResult::MismatchPointPositions:
		return TEXT("MismatchPointPositions");
	default:
		ensureMsgf(false, TEXT("Unknown result type"));
		return TEXT("Unknown");
	}
}

PVMockTreeCollection::CompareResult PVMockTreeCollection::Compare(const FManagedArrayCollection& Collection, bool bCheckPointPositions)
{
	const PV::Facades::FPointFacade InputPointFacade(Collection);
	const PV::Facades::FBranchFacade InputBranchFacade(Collection);
	if (!InputPointFacade.IsValid() || !InputBranchFacade.IsValid())
	{
		return CompareResult::InvalidCollection;
	}

	const TSharedRef<FManagedArrayCollection> BaselineCollection = PVMockTreeCollection::CreateCollection();

	const PV::Facades::FPointFacade BaselinePointFacade(*BaselineCollection);
	const PV::Facades::FBranchFacade BaselineBranchFacade(*BaselineCollection);

	if (InputPointFacade.GetPositions().Num() != BaselinePointFacade.GetPositions().Num())
	{
		return CompareResult::MismatchNrOfPoints;
	}

	if (InputBranchFacade.GetBranchNumbers().Num() != BaselineBranchFacade.GetBranchNumbers().Num())
	{
		return CompareResult::MismatchNrOfBranches;
	}

	if (bCheckPointPositions)
	{
		for (int32 i = 0; i < InputPointFacade.GetPositions().Num(); ++i)
		{
			const FVector3f& PointA = InputPointFacade.GetPosition(i);
			const FVector3f& PointB = BaselinePointFacade.GetPosition(i);

			if (!PointA.Equals(PointB))
			{
				return CompareResult::MismatchPointPositions;
			}
		}
	}

	return CompareResult::Success;
}

TSharedRef<FManagedArrayCollection> PVMockTreeCollection::CreateCollection()
{
	const FPVBranchHierarchyDescription BranchHierarchy = PV::ImportHelper::CreateBranchHierarchyFromPoints(PVMockTree::Points, PVMockTree::PointsRadii, PVMockTree::BranchPointIndices);

	TSharedRef<FManagedArrayCollection> OutCollection = MakeShared<FManagedArrayCollection>();
	const bool bResult = PV::ImportHelper::GenerateGrowthDataFromBranchHierarchy(*OutCollection, BranchHierarchy);
	check(bResult != false); // Mock tree is staticly defined to always be valid, so it should always return valid growth data

	return OutCollection;
}

void PVMockTreeCollection::AddNjordPixelIndex(FManagedArrayCollection& InOutSkeleton)
{
	PV::FPointNjordPixelIndexAttribute::AddAttribute(InOutSkeleton);
	PV::AttributesHelper::ComputeNjordPixelIndex(PV::AttributesHelper::FComputeNjordPixelIndexAttributes(InOutSkeleton));
}

FManagedArrayCollection PVMockTreeCollection::MakeSkeleton(
	const TArray<FVector3f>& InPoints,
	const TArray<TArray<int32>>& InBranchPointIndices)
{
	TArray<float> PointRadii;
	PointRadii.Init(1.0f, InPoints.Num());

	FManagedArrayCollection Skeleton;
	PV::ImportHelper::GenerateGrowthDataFromBranchHierarchy(
		Skeleton, PV::ImportHelper::CreateBranchHierarchyFromPoints(InPoints, PointRadii, InBranchPointIndices));

	AddNjordPixelIndex(Skeleton);

	return Skeleton;
}

FManagedArrayCollection PVMockTreeCollection::MakeMockTreeSkeleton()
{
	return MakeSkeleton(PVMockTree::Points, PVMockTree::BranchPointIndices);
}

#endif // WITH_DEV_AUTOMATION_TESTS
