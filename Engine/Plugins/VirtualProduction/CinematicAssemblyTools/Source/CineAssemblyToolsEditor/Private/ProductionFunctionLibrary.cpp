// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProductionFunctionLibrary.h"

#include "Algo/Find.h"
#include "CineAssembly.h"
#include "CineAssemblyEditorFunctionLibrary.h"
#include "CineAssemblyFactory.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchema.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

UProductionSettings* UProductionFunctionLibrary::GetProductionSettings()
{
	return GetMutableDefault<UProductionSettings>();
}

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

bool UProductionFunctionLibrary::GetProductionExtendedData(FGuid ProductionID, const UScriptStruct* DataStruct, FInstancedStruct& OutData)
{
	if (DataStruct == nullptr)
	{
		return false;
	}

	const UProductionSettings* ProductionSettings = GetDefault<UProductionSettings>();
	if (FConstStructView FoundStruct = ProductionSettings->GetProductionExtendedData(ProductionID, *DataStruct); FoundStruct.IsValid())
	{
		OutData.InitializeAs(DataStruct, FoundStruct.GetMemory());
		return true;
	}

	return false;
}

bool UProductionFunctionLibrary::SetProductionExtendedData(FGuid ProductionID, const FInstancedStruct& Data)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	return ProductionSettings->SetProductionExtendedData(ProductionID, Data);
}

UCineAssembly* UProductionFunctionLibrary::CreateAssembly(UCineAssemblySchema* Schema, TSoftObjectPtr<UWorld> Level, TSoftObjectPtr<UCineAssembly> ParentAssembly, const TMap<FString, FString>& Metadata, const FString& Path, const FString& Name, bool bUseDefaultNameFromSchema)
{
	// If the supplied path is a virtual path, strip off the "/All" from the beginning before proceeding
	FString CreatePath = Path;
	if (CreatePath.StartsWith(TEXT("/All/")))
	{
		CreatePath.RemoveFromStart(TEXT("/All"));
	}

	// Now, make sure that the supplied path is actually valid.
	if (!FPackageName::IsValidPath(CreatePath))
	{
		UE_LOGF(LogTemp, Error, "Could not create Cine Assembly asset because the path '%ls' is not valid", *Path);
		return nullptr;
	}

	UCineAssembly* NewAssembly = NewObject<UCineAssembly>(GetTransientPackage(), NAME_None, RF_Transient);
	NewAssembly->InitializeFromSchema(Schema);

	NewAssembly->SetLevel(Level);
	NewAssembly->SetParentAssembly(ParentAssembly);

	// Associate the current active production with this assembly
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	TOptional<const FCinematicProduction> ActiveProduction = ProductionSettings->GetActiveProduction();
	if (ActiveProduction.IsSet())
	{
		NewAssembly->Production = ActiveProduction->ProductionID;
		NewAssembly->ProductionName = ActiveProduction->ProductionName;
	}

	UCineAssemblyEditorFunctionLibrary::AddMetadataToAssembly(NewAssembly, Metadata);

	if (!Schema || !bUseDefaultNameFromSchema)
	{
		NewAssembly->AssemblyName.Template = Name;
		NewAssembly->AssemblyName.Resolved = FText::FromString(Name);
	}

	UCineAssemblyFactory::CreateConfiguredAssembly(NewAssembly, CreatePath);

	UCineAssemblyFactory::DuplicateSubsequences(NewAssembly);
	UCineAssemblyFactory::DuplicateAssociatedAssets(NewAssembly);

	return NewAssembly;
}
