// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantBudVectorsFacade.h"
#include "Facades/MegaPlantAttributesNames.h"

namespace MegaPlants::Facades
{
	FBudVectorsFacade::FBudVectorsFacade(FManagedArrayCollection& InCollection)
			: BudDirection(InCollection, AttributeNames::BudDirection, GroupNames::PointGroup)
	{}

	FBudVectorsFacade::FBudVectorsFacade(const FManagedArrayCollection& InCollection)
		: BudDirection(InCollection, AttributeNames::BudDirection, GroupNames::PointGroup)
	{}

	bool FBudVectorsFacade::IsValid() const
	{
		return BudDirection.IsValid();
	}

	const TArray<FVector3f>& FBudVectorsFacade::GetBudDirection(int32 Index) const
	{
		if(BudDirection.IsValid() && BudDirection.IsValidIndex(Index))
		{
			return BudDirection[Index];
		}

		static const TArray<FVector3f> EmptyBudDirections;
		return EmptyBudDirections;
	}

	TManagedArray<TArray<FVector3f>>& FBudVectorsFacade::ModifyBudDirections()
	{
		return BudDirection.Modify();
	}

	const TManagedArray<TArray<FVector3f>>& FBudVectorsFacade::GetBudDirections() const
	{
		return BudDirection.Get();
	}
}
