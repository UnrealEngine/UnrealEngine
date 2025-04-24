// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProductionFunctionLibrary.h"

#include "Algo/Find.h"
#include "AssetToolsModule.h"
#include "CineAssembly.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchema.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
#include "NamingTokensEngineSubsystem.h"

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

UCineAssembly* UProductionFunctionLibrary::CreateAssembly(UCineAssemblySchema* Schema, TSoftObjectPtr<UWorld> Level, TMap<FString, FString> Metadata, const FString& Path, const FString& Name, bool bUseDefaultNameFromSchema)
{
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

	// We need a valid name for the initial asset creation, even if we are going to rename it later.
	FString InitialName = Name;
	if (InitialName.IsEmpty())
	{
		InitialName = TEXT("NewCineAssembly");
	}

	FString UniquePackageName;
	FString UniqueAssetName;
	AssetTools.CreateUniqueAssetName(Path / InitialName, TEXT(""), UniquePackageName, UniqueAssetName);

	// Create the new assembly with a unique name. 
	// No factory is provided, because we need to set the schema and metadata on the Assembly asset first, before we can create any SubAssemblies.
	UCineAssembly* NewAssembly = Cast<UCineAssembly>(AssetTools.CreateAsset(UniqueAssetName, FPaths::GetPath(UniquePackageName), UCineAssembly::StaticClass(), nullptr));

	NewAssembly->Level = Level.ToSoftObjectPath();
	NewAssembly->SetSchema(Schema);

	// Do the same setup that ULevelSequence assets do when they are created
	NewAssembly->Initialize();

	const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

	FFrameRate TickResolution = NewAssembly->GetMovieScene()->GetTickResolution();
	NewAssembly->GetMovieScene()->SetPlaybackRange((MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame(), (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value);

	AddMetadataToAssembly(NewAssembly, Metadata);

	if (Schema && bUseDefaultNameFromSchema)
	{
		NewAssembly->AssemblyName.Template = Schema->DefaultAssemblyName;

		if (!NewAssembly->AssemblyName.Template.IsEmpty())
		{
			RenameAssembly(NewAssembly);
		}
	}
	else
	{
		NewAssembly->AssemblyName.Template = UniqueAssetName;
		NewAssembly->AssemblyName.Resolved = FText::FromString(UniqueAssetName);
	}

	NewAssembly->CreateSubAssemblies();

	return NewAssembly;
}

void UProductionFunctionLibrary::AddMetadataToAssembly(UCineAssembly* Assembly, TMap<FString, FString> Metadata)
{
	const UCineAssemblySchema* Schema = Assembly->GetSchema();

	for (const TPair<FString, FString>& Pair : Metadata)
	{
		const FAssemblyMetadataDesc* MetadataDesc = Schema ? Algo::FindBy(Schema->AssemblyMetadata, Pair.Key, &FAssemblyMetadataDesc::Key) : nullptr;

		if (MetadataDesc)
		{
			if (MetadataDesc->Type == ECineAssemblyMetadataType::String)
			{
				Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
			}
			else if (MetadataDesc->Type == ECineAssemblyMetadataType::Bool)
			{
				Assembly->SetMetadataAsBool(Pair.Key, Pair.Value.ToBool());
			}
			else if (MetadataDesc->Type == ECineAssemblyMetadataType::Number)
			{
				Assembly->SetMetadataAsNumber(Pair.Key, FCString::Atof(*Pair.Value));
			}
			else if (MetadataDesc->Type == ECineAssemblyMetadataType::AssetPath)
			{
				Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
			}
			else if (MetadataDesc->Type == ECineAssemblyMetadataType::CineAssembly)
			{
				Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
			}
		}
		else
		{
			// If the metadata string does not match anything specified by the schema, simply add the metadata as a string.
			Assembly->InstanceMetadata.Add(*Pair.Key, Pair.Value);
			Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
		}
	}
}

void UProductionFunctionLibrary::RenameAssembly(UCineAssembly* Assembly)
{
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

	// Add the cine assembly being created to the naming token context
	UCineAssemblyNamingTokensContext* NamingTokenContext = NewObject<UCineAssemblyNamingTokensContext>();
	NamingTokenContext->Assembly = Assembly;

	FNamingTokenFilterArgs FilterArgs;
	FilterArgs.AdditionalNamespacesToInclude.Add(UCineAssemblyNamingTokens::TokenNamespace);

	// Evaluate the default assembly name to resolve any tokens 
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(Assembly->AssemblyName.Template, FilterArgs, { NamingTokenContext });

	Assembly->AssemblyName.Resolved = Result.EvaluatedText;

	// Resolve the default assembly path from teh schema, which will be added to the new desired package path
	FString DefaultAssemblyPath;
	if (const UCineAssemblySchema* Schema = Assembly->GetSchema())
	{
		if (!Schema->DefaultAssemblyPath.IsEmpty())
		{
			Result = NamingTokensSubsystem->EvaluateTokenString(Schema->DefaultAssemblyPath, FilterArgs, { NamingTokenContext });
			DefaultAssemblyPath = Result.EvaluatedText.ToString();
		}
	}

	// We now need to rename the asset (which was originally created with a default name) to the resolved default assembly name
	const FSoftObjectPath OldObjectPath = FSoftObjectPath(Assembly);

	// Ensure that the resolved assembly name is actually unique
	const FString DesiredPackageName = FPaths::GetPath(Assembly->GetPathName()) / DefaultAssemblyPath / Assembly->AssemblyName.Resolved.ToString();

	FString UniquePackageName;
	FString UniqueAssetName;
	AssetTools.CreateUniqueAssetName(DesiredPackageName, TEXT(""), UniquePackageName, UniqueAssetName);

	// If we had to add anything to the assembly name to make it unique, update the assembly name template to match
	if (UniqueAssetName != Assembly->AssemblyName.Resolved.ToString())
	{
		Assembly->AssemblyName.Template = UniqueAssetName;
		Assembly->AssemblyName.Resolved = FText::FromString(UniqueAssetName);
	}

	const FTopLevelAssetPath NewAssetPath(*UniquePackageName, *UniqueAssetName);
	const FSoftObjectPath NewObjectPath(NewAssetPath);

	if (OldObjectPath != NewObjectPath)
	{
		FAssetRenameData RenameData = FAssetRenameData(OldObjectPath, NewObjectPath);
		AssetTools.RenameAssets({ RenameData });
	}
}

