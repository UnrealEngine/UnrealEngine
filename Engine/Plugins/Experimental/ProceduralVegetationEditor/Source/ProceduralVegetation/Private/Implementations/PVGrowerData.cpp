// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerData.h"

#include "Engine/SkeletalMesh.h"
#include "GeometryCollection/GeometryCollectionComponent.h"

void UPVGrowerData::AddPoint(TObjectPtr<UPVGrowerPoint> Point, TObjectPtr<UPVGrowerPrimitive> Primitive, bool bAddToBranch /*= true*/)
{
	MaxBudNumber += 1;
	Point->Bud.BudNumber = MaxBudNumber;
	if (bAddToBranch)
	{
		Primitive->BranchBuds.Add(MaxBudNumber);
	}
	Point->Primitive = Primitive;
	Points.Add(Point);
	BudNumberIndexMap.Add(MaxBudNumber , Points.Num() - 1);
}

void UPVGrowerData::RemovePoint(int32 BudNumber)
{
	if (!BudNumberIndexMap.Contains(BudNumber))
	{
		return;
	}

	UPVGrowerPoint* Point = Points[BudNumberIndexMap[BudNumber]];

	if (Point && Point->Primitive)
	{
		Point->Primitive->BranchBuds.Remove(BudNumber);
	}
	
	int32 Index = BudNumberIndexMap[BudNumber];
	int LastIndex = Points.Num() - 1;

	if (Index != LastIndex)
	{
		TObjectPtr<UPVGrowerPoint> LastPoint = Points[LastIndex];
		Points.Swap(Index, LastIndex);

		BudNumberIndexMap[LastPoint->Bud.BudNumber] = Index;
	}
	
	Points.RemoveAt(LastIndex);
	BudNumberIndexMap.Remove(BudNumber);
}

int32 UPVGrowerData::GetPointIndex(int32 BudNumber)
{
	if (!BudNumberIndexMap.Contains(BudNumber))
	{
		return INDEX_NONE;
	}
	
	return BudNumberIndexMap[BudNumber];
}

TObjectPtr<UPVGrowerPoint> UPVGrowerData::GetPoint(int32 BudNumber)
{
	if (!BudNumberIndexMap.Contains(BudNumber))
	{
		return nullptr;
	}
	
	return Points[BudNumberIndexMap[BudNumber]];
}

int32 UPVGrowerData::GetPrimitiveIndex(int32 BranchNumber) const
{
	return Primitives.IndexOfByPredicate([BranchNumber](UPVGrowerPrimitive* Primitive)
		{
			return Primitive->BranchNumber == BranchNumber;
		});
}

UPVGrowerPrimitive* UPVGrowerData::GetPrimitive(int32 BranchNumber) const
{
	auto Primitive = Primitives.FindByPredicate([BranchNumber](UPVGrowerPrimitive* Primitive)
		{
			return Primitive->BranchNumber == BranchNumber;
		});

	if (Primitive)
	{
		return *Primitive;
	}

	return nullptr;
}

void UPVGrowerData::RemovePrimitive(UPVGrowerPrimitive* RemoveItem)
{
	Primitives.Remove(RemoveItem);
}

TArray<UPVGrowerPrimitive*> UPVGrowerData::GetPointPrimitives(UPVGrowerPoint* Point) const
{
	TArray<UPVGrowerPrimitive*> PointPrimitives;
	for (const UPVGrowerPoint* NeighborPoint : Point->Neighbors)
	{
		PointPrimitives.AddUnique(NeighborPoint->Primitive);
	}

	return PointPrimitives;
}

TArray<UPVGrowerPrimitive*> UPVGrowerData::GetSourceBudPrimitives(int32 SourceBudNumber) const
{
	TArray<UPVGrowerPrimitive*> BudPrimitives;
	for (UPVGrowerPrimitive* Primitive : Primitives)
	{
		if (Primitive->BranchSourceBudNumber == SourceBudNumber)
		{
			BudPrimitives.AddUnique(Primitive);
		}
	}

	return BudPrimitives;
}
