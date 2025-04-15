// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProductionFunctionLibrary.h"

const TArray<FCinematicProduction> UProductionFunctionLibrary::GetAllProductions()
{
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	return ProductionSettings->GetProductions();
}

bool UProductionFunctionLibrary::GetProduction(FGuid ProductionID, FCinematicProduction& Production)
{
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	TOptional<const FCinematicProduction> FoundProduction = ProductionSettings->GetProduction(ProductionID);
	if (FoundProduction.IsSet())
	{
		Production = FoundProduction.GetValue();
		return true;
	}

	Production.ProductionID.Invalidate();
	return false;
}

bool UProductionFunctionLibrary::GetActiveProduction(FCinematicProduction& Production)
{
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	TOptional<const FCinematicProduction> FoundProduction = ProductionSettings->GetActiveProduction();
	if (FoundProduction.IsSet())
	{
		Production = FoundProduction.GetValue();
		return true;
	}

	Production.ProductionID.Invalidate();
	return false;
}

void UProductionFunctionLibrary::SetActiveProduction(FCinematicProduction Production)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->SetActiveProduction(Production.ProductionID);
}

void UProductionFunctionLibrary::SetActiveProductionByID(FGuid ProductionID)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->SetActiveProduction(ProductionID);
}

void UProductionFunctionLibrary::ClearActiveProduction()
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->SetActiveProduction(FGuid());
}

bool UProductionFunctionLibrary::IsActiveProduction(FGuid ProductionID)
{
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	return ProductionSettings->IsActiveProduction(ProductionID);
}

void UProductionFunctionLibrary::AddProduction(FCinematicProduction Production)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->AddProduction(Production);
}

void UProductionFunctionLibrary::DeleteProduction(FGuid ProductionID)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->DeleteProduction(ProductionID);
}

void UProductionFunctionLibrary::RenameProduction(FGuid ProductionID, FString NewName)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->RenameProduction(ProductionID, NewName);
}
