// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerData.h"

void FPVBudDevelopment::SetData(const TArray<int>& InArray)
{
	if (ensure(InArray.Num() == 6))
	{
		Generation = InArray[0];
		BudAge = InArray[1];
		BranchAge = InArray[2];
		AgeSenescense = InArray[3];
		LightSenescense = InArray[4];
		RelativeBudAge = InArray[5];
	}
}

void FPVBudDirection::SetData(const TArray<FVector3f>& InArray)
{
	if (ensure(InArray.Num() == 6))
	{
		Apical = FVector(InArray[0]);
		Axillary = FVector(InArray[1]);
		LightOptimal = FVector(InArray[2]);
		LightSubOptimal = FVector(InArray[3]);
		CurveGuide = FVector(InArray[4]);
		UpVector = FVector(InArray[5]);
	}
}

void FPVBudHarmoneLevels::SetData(const TArray<float>& InArray)
{
	if (ensure(InArray.Num() == 6))
	{
		Apical = InArray[0];
		Axillary = InArray[1];
		AxillaryInhibition = InArray[2];
		Radical = InArray[3];
		Ethylene = InArray[4];
		Cykininin = InArray[5];
	}
}

void FPVBudLateralMeristem::SetData(const TArray<float>& InArray)
{
	if (ensure(InArray.Num() == 7))
	{
		LateralMeristem = InArray[0];
		Multiplier = InArray[1];
		Inactive = InArray[2];
		Davinci = InArray[3];
		ParentDot = InArray[4];
		RootDistance = InArray[5];
		Degredation = InArray[6];
	}
}

void FPVBudLightDetected::SetData(const TArray<float>& InArray)
{
	if (ensure(InArray.Num() == 4))
	{
		Available = InArray[0];
		Resource = InArray[1];
		Branch = InArray[2];
		Collision = InArray[3];
	}
}

void FPVBudStatus::SetData(const TArray<int>& InArray)
{
	if (ensure(InArray.Num() == 10))
	{
		ApicalMeristem = InArray[0];
		Codominant = InArray[1];
		Axillary = InArray[2];
		Seed = InArray[3];
		Dormant = InArray[4];
		Triggered = InArray[5];
		NumTriggered = InArray[6];
		Inactive = InArray[7];
		BrokenTip = InArray[8];
		Broken = InArray[9];
	}
}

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

void UPVGrowerData::AddPoint(TObjectPtr<UPVGrowerPoint> Point, int32 BudNumber)
{
	Points.Add(Point);
	BudNumberIndexMap.Add(BudNumber , Points.Num() - 1);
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

TObjectPtr<UPVGrowerPoint> UPVGrowerData::GetPoint(int32 BudNumber) const
{
	if (!BudNumberIndexMap.Contains(BudNumber))
	{
		return nullptr;
	}
	
	return Points[BudNumberIndexMap[BudNumber]];
}

TObjectPtr<UPVGrowerPoint> UPVGrowerData::GetPointFromIndex(int32 PointIndex) const
{
	if (Points.IsValidIndex(PointIndex))
	{
		return Points[PointIndex];
	}

	return nullptr;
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
