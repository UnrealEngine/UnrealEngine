// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECASaveCommands.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"
#include "UObject/Linker.h"
#include "FileHelpers.h"

// Self-registration — no other files need modification
REGISTER_ECA_COMMAND(FECACommand_IsAssetDirty)
REGISTER_ECA_COMMAND(FECACommand_SaveAsset)
REGISTER_ECA_COMMAND(FECACommand_SaveAllDirty)
REGISTER_ECA_COMMAND(FECACommand_SaveAndCompileBlueprint)

//----------------------------------------------------------------------
// Shared helper: resolve asset path to loaded UObject + its UPackage
//----------------------------------------------------------------------
namespace ECASaveHelpers
{
	struct FResolvedAsset
	{
		UObject* Asset = nullptr;
		UPackage* Package = nullptr;
	};

	static FECACommandResult ResolveAsset(const FString& AssetPath, FResolvedAsset& OutResolved)
	{
		OutResolved.Asset = LoadObject<UObject>(nullptr, *AssetPath);
		if (!OutResolved.Asset)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Asset not found: %s"), *AssetPath));
		}

		OutResolved.Package = OutResolved.Asset->GetPackage();
		if (!OutResolved.Package)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Could not get package for asset: %s"), *AssetPath));
		}

		return FECACommandResult::Success();
	}

	static FString GetPackageExtension(UPackage* Package)
	{
		return Package->ContainsMap()
			? FPackageName::GetMapPackageExtension()
			: FPackageName::GetAssetPackageExtension();
	}

	static bool SavePackageToDisk(UPackage* Package, UObject* Asset)
	{
		FString PackageFileName = FPackageName::LongPackageNameToFilename(
			Package->GetName(), GetPackageExtension(Package));

		// Detach any active file loaders before writing so SavePackage can
		// open the file for writing. Without this, materials with modified
		// graph nodes crash in FinalizeFile because the old loader still
		// holds a read handle on the .uasset file.
		ResetLoaders(Package);

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		bool bSaved = UPackage::SavePackage(Package, Asset, *PackageFileName, SaveArgs);

		if (bSaved)
		{
			UE_LOG(LogTemp, Log, TEXT("[ECABridge] Saved %s"), *PackageFileName);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[ECABridge] Failed to save %s"), *PackageFileName);
		}

		return bSaved;
	}

	static bool ShouldSkipPackage(UPackage* Package)
	{
		if (Package->HasAnyFlags(RF_Transient))
		{
			return true;
		}

		FString PackageName = Package->GetName();
		return PackageName == TEXT("Transient")
			|| PackageName.StartsWith(TEXT("/Temp/"))
			|| PackageName.StartsWith(TEXT("/Engine/"))
			|| PackageName.StartsWith(TEXT("/Script/"));
	}
}

//----------------------------------------------------------------------
// is_asset_dirty
//----------------------------------------------------------------------

FECACommandResult FECACommand_IsAssetDirty::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	ECASaveHelpers::FResolvedAsset Resolved;
	FECACommandResult ResolveResult = ECASaveHelpers::ResolveAsset(AssetPath, Resolved);
	if (!ResolveResult.bSuccess)
	{
		return ResolveResult;
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetBoolField(TEXT("is_dirty"), Resolved.Package->IsDirty());
	Result->SetStringField(TEXT("package_name"), Resolved.Package->GetName());
	return FECACommandResult::Success(Result);
}

//----------------------------------------------------------------------
// save_asset
//----------------------------------------------------------------------

FECACommandResult FECACommand_SaveAsset::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	ECASaveHelpers::FResolvedAsset Resolved;
	FECACommandResult ResolveResult = ECASaveHelpers::ResolveAsset(AssetPath, Resolved);
	if (!ResolveResult.bSuccess)
	{
		return ResolveResult;
	}

	bool bWasDirty = Resolved.Package->IsDirty();

	// Use the full editor save pipeline (same as Ctrl+S) which calls
	// EnsureLoadingComplete + ResetLoaders before SavePackage. The bare
	// UPackage::SavePackage call crashes on materials with modified graphs
	// because the old file loader still holds a read handle on the .uasset.
	TArray<UPackage*> PackagesToSave;
	PackagesToSave.Add(Resolved.Package);
	if (!UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, /*bOnlyDirty=*/false))
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Failed to save package: %s"), *Resolved.Package->GetName()));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetBoolField(TEXT("saved"), true);
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("package_name"), Resolved.Package->GetName());
	Result->SetBoolField(TEXT("was_dirty"), bWasDirty);
	return FECACommandResult::Success(Result);
}

//----------------------------------------------------------------------
// save_all_dirty
//----------------------------------------------------------------------

FECACommandResult FECACommand_SaveAllDirty::Execute(const TSharedPtr<FJsonObject>& Params)
{
	TArray<TSharedPtr<FJsonValue>> SavedArray;
	TArray<TSharedPtr<FJsonValue>> FailedArray;
	int32 SavedCount = 0;
	int32 FailedCount = 0;

	for (TObjectIterator<UPackage> It; It; ++It)
	{
		UPackage* Package = *It;

		if (!Package->IsDirty() || ECASaveHelpers::ShouldSkipPackage(Package))
		{
			continue;
		}

		FString PackageName = Package->GetName();

		TArray<UPackage*> SinglePackage;
		SinglePackage.Add(Package);
		if (UEditorLoadingAndSavingUtils::SavePackages(SinglePackage, /*bOnlyDirty=*/false))
		{
			SavedCount++;
			SavedArray.Add(MakeShared<FJsonValueString>(PackageName));
		}
		else
		{
			FailedCount++;
			FailedArray.Add(MakeShared<FJsonValueString>(PackageName));
		}
	}

	TSharedPtr<FJsonObject> Result = MakeResult();

	// Optional post-save validation
	bool bValidate = false;
	GetBoolParam(Params, TEXT("validate"), bValidate, false);
	int32 ValidationErrors   = 0;
	int32 ValidationWarnings = 0;
	if (bValidate && SavedCount > 0)
	{
		UEditorValidatorSubsystem* ValidatorSubsystem = GEditor
			? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>()
			: nullptr;
		if (ValidatorSubsystem)
		{
			FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
			if (AssetRegistryModule)
			{
				IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
				TArray<FAssetData> AssetsToValidate;
				for (const TSharedPtr<FJsonValue>& SavedVal : SavedArray)
				{
					FString PkgName;
					if (SavedVal.IsValid() && SavedVal->TryGetString(PkgName))
					{
						TArray<FAssetData> Found;
						AssetRegistry.GetAssetsByPackageName(FName(*PkgName), Found);
						AssetsToValidate.Append(Found);
					}
				}
				if (!AssetsToValidate.IsEmpty())
				{
					FValidateAssetsSettings ValidationSettings;
					ValidationSettings.bSkipExcludedDirectories = false;
					ValidationSettings.bCollectPerAssetDetails  = false;
					ValidationSettings.bShowIfNoFailures        = false;
					FValidateAssetsResults ValidationResults;
					ValidatorSubsystem->ValidateAssetsWithSettings(AssetsToValidate, ValidationSettings, ValidationResults);
					ValidationErrors   = ValidationResults.NumInvalid;
					ValidationWarnings = ValidationResults.NumWarnings;
				}
			}
		}
	}

	Result->SetNumberField(TEXT("saved_count"),   SavedCount);
	Result->SetNumberField(TEXT("failed_count"),  FailedCount);
	Result->SetArrayField (TEXT("saved_packages"), SavedArray);
	if (FailedCount > 0)
	{
		Result->SetArrayField(TEXT("failed_packages"), FailedArray);
	}
	if (bValidate)
	{
		Result->SetNumberField(TEXT("validation_errors"),   ValidationErrors);
		Result->SetNumberField(TEXT("validation_warnings"), ValidationWarnings);
	}
	return FECACommandResult::Success(Result);
}

//----------------------------------------------------------------------
// save_and_compile_blueprint
//----------------------------------------------------------------------

FECACommandResult FECACommand_SaveAndCompileBlueprint::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString BlueprintPath;
	if (!GetStringParam(Params, TEXT("blueprint_path"), BlueprintPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: blueprint_path"));
	}

	UBlueprint* Blueprint = LoadBlueprintByPath(BlueprintPath);
	if (!Blueprint)
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Blueprint not found: %s"), *BlueprintPath));
	}

	// Step 1: Compile
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	bool bHasErrors = Blueprint->Status == BS_Error;

	// Collect compile error messages from graph nodes
	TArray<FString> CompileErrors;
	if (bHasErrors)
	{
		auto CollectErrors = [&CompileErrors](const TArray<TObjectPtr<UEdGraph>>& Graphs)
		{
			for (UEdGraph* Graph : Graphs)
			{
				if (!Graph) continue;
				for (UEdGraphNode* Node : Graph->Nodes)
				{
					if (Node && Node->bHasCompilerMessage && Node->ErrorType <= EMessageSeverity::Error)
					{
						CompileErrors.Add(FString::Printf(TEXT("[%s] %s: %s"),
							*Graph->GetName(), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Node->ErrorMsg));
					}
				}
			}
		};
		CollectErrors(Blueprint->UbergraphPages);
		CollectErrors(Blueprint->FunctionGraphs);
	}

	// Step 2: Save (always — even with compile errors, persist WIP)
	UPackage* Package = Blueprint->GetPackage();
	TArray<UPackage*> PackagesToSave;
	PackagesToSave.Add(Package);
	bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, /*bOnlyDirty=*/false);

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetBoolField(TEXT("compiled"), true);
	Result->SetBoolField(TEXT("has_errors"), bHasErrors);
	if (!CompileErrors.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> ErrArr;
		for (const FString& E : CompileErrors) ErrArr.Add(MakeShared<FJsonValueString>(E));
		Result->SetArrayField(TEXT("compile_errors"), ErrArr);
	}
	Result->SetStringField(TEXT("status"), bHasErrors ? TEXT("Error") : TEXT("Success"));
	Result->SetStringField(TEXT("blueprint_path"), BlueprintPath);
	Result->SetStringField(TEXT("package_name"), Package->GetName());
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (!bSaved)
	{
		Result->SetStringField(TEXT("save_error"), FString::Printf(
			TEXT("Failed to save package: %s"), *Package->GetName()));
	}
	return FECACommandResult::Success(Result);
}
