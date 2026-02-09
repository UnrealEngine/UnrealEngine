// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeCoreMLModelDataFactory.h"

#include "Editor.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NNEModelData.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLUtils.h"
#include "Subsystems/ImportSubsystem.h"

UNNERuntimeCoreMLModelDataFactory::UNNERuntimeCoreMLModelDataFactory(const FObjectInitializer& ObjectInitializer) : UFactory(ObjectInitializer)
{
	bCreateNew = false;
	bEditorImport = true;
	SupportedClass = UNNEModelData::StaticClass();
	ImportPriority = DefaultImportPriority + 100;
	Formats.Add(TEXT("mlmodel;Core ML model format"));
	Formats.Add(TEXT("json;Core ML ML Program format"));
}

UObject* UNNERuntimeCoreMLModelDataFactory::FactoryCreateFile(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled)
{
	SCOPED_NAMED_EVENT_TEXT("UNNERuntimeCoreMLModelDataFactory::FactoryCreateFile", FColor::Magenta);
	
	using namespace UE::NNERuntimeCoreML;

	const FString Extension = FPaths::GetExtension(Filename);
	check(Extension == TEXT("mlmodel") || Extension == TEXT("json"));

	const bool bIsMLModel = Extension == TEXT("mlmodel");
	const FString Type = bIsMLModel ? TEXT("mlmodel") : TEXT("mlpackage");

	// Determine the correct asset name
	FString AssetName = InName.ToString();
	UObject* Parent = InParent;

	const FString ParentPath = FPaths::GetPath(Filename);

	if (!bIsMLModel)
	{
		// Extract name from "ModelName.mlpackage"
		AssetName = FPaths::GetBaseFilename(ParentPath);

		// Create new package with correct name
		const FString PackageName = FPackageName::GetLongPackagePath(InParent->GetName());
		const FString NewPackageName = PackageName / AssetName;
		
		UPackage* Pkg = CreatePackage(*NewPackageName);
		if(!ensure(Pkg))
		{
			UE_LOG(LogNNERuntimeCoreML, Error, TEXT("Failed to create package '%s' for asset '%s'"), *NewPackageName, *AssetName);
			GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, nullptr);
			return nullptr;
		}

		Pkg->FullyLoad();
		Parent = Pkg;

		UObject* ExistingObject = StaticFindObject(UObject::StaticClass(), Pkg, *AssetName);
		if (ExistingObject)
		{
			// Overwrite existing asset if it's the same type, otherwise cancel import to avoid data loss
			if (DoesSupportClass(ExistingObject->GetClass()))
			{
				UE_LOG(LogNNERuntimeCoreML, Log, TEXT("Replaced existing Core ML asset '%s' in package '%s'."), *AssetName, *NewPackageName);
			}
			else
			{
				UE_LOG(LogNNERuntimeCoreML, Warning, TEXT("An asset named '%s' already exists in package '%s', will not import."), *AssetName, *NewPackageName);

				bOutOperationCanceled = true;

				GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, nullptr);
				return nullptr;
			}
		}
	}

	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPreImport(this, InClass, Parent, FName(*AssetName), *Type);
	
	TArray64<uint8> Data;
	if (bIsMLModel)
	{
		if (!FFileHelper::LoadFileToArray(Data, *Filename))
		{
			UE_LOG(LogNNERuntimeCoreML, Error, TEXT("Failed to load file '%s' to array"), *Filename);
			GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, nullptr);
			return nullptr;
		}
	}
	else
	{
		if (!LoadDirectoryToArray(Data, *ParentPath))
		{
			UE_LOG(LogNNERuntimeCoreML, Error, TEXT("Failed to load folder '%s' to array"), *ParentPath);
			GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, nullptr);
			return nullptr;
		}
	}

	UNNEModelData* ModelData = NewObject<UNNEModelData>(Parent, InClass, FName(*AssetName), Flags);
	check(ModelData)

	ModelData->Init(Type, Data);

	GEditor->GetEditorSubsystem<UImportSubsystem>()->BroadcastAssetPostImport(this, ModelData);
	return ModelData;
}

bool UNNERuntimeCoreMLModelDataFactory::FactoryCanImport(const FString & Filename)
{
	if (Filename.EndsWith(TEXT(".mlmodel")))
	{
		return true;
	}
	
	const FString CleanFilename = FPaths::GetCleanFilename(Filename);
	const FString ParentPath = FPaths::GetPath(Filename);
	if (CleanFilename == TEXT("Manifest.json") && ParentPath.EndsWith(TEXT(".mlpackage")))
	{
		return true;
	}

	return false;
}
