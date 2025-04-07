// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPackageFactory.h"

#include "Import/MetaHumanImport.h"
#include "MetaHumanAssetReport.h"
#include "MetaHumanSDKSettings.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "UI/SImportSummary.h"

#include "FileUtilities/ZipArchiveReader.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "GroomAsset.h"
#include "HAL/PlatformFileManager.h"
#include "JsonObjectConverter.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "MetaHumanPackageFactory"

UMetaHumanPackageFactory::UMetaHumanPackageFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	const UMetaHumanSDKSettings* Settings = GetDefault<UMetaHumanSDKSettings>();
	if (Settings->bShowMetaHumanManager)
	{
		bCreateNew = false;
		bEditorImport = true;
		bEditAfterNew = false;
		bText = false;
		SupportedClass = UObject::StaticClass();
		Formats.Add(TEXT("mhpkg;MetaHuman Package file"));
	}
}

FText UMetaHumanPackageFactory::GetToolTip() const
{
	return LOCTEXT("MetaHumanPackageDescription", "A package containing MetaHuman assets");
}

bool UMetaHumanPackageFactory::FactoryCanImport(const FString& Filename)
{
	return FPaths::GetExtension(Filename) == TEXT("mhpkg");
}

using namespace UE::MetaHuman;
UObject* UMetaHumanPackageFactory::ImportObject(UClass* InClass, UObject* InOuter, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, bool& OutCanceled)
{
	// Read the manifest from the archive
	TStrongObjectPtr<UMetaHumanAssetReport> Report(NewObject<UMetaHumanAssetReport>());
	IFileHandle* ArchiveFile = FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Filename);
	TSharedPtr<FZipArchiveReader> ZipReader = MakeShared<FZipArchiveReader>(ArchiveFile);
	TArray<uint8> FileContents;
	ZipReader->TryReadFile(TEXT("Manifest.json"), FileContents);
	FString ReadData(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));
	FMetaHumanAssetDescription SourceDescription;
	FJsonObjectConverter::JsonObjectStringToUStruct(ReadData, &SourceDescription);

	UObject* MainObject = nullptr;
	if (SourceDescription.AssetType == EMetaHumanAssetType::MetaHuman)
	{
		FString SourcePath = FPaths::GetPath(FPaths::GetPath(SourceDescription.DependentPackages[0].ToString()));
		FMetaHumanImportDescription ImportParams{
			SourceDescription.Name.ToString(),
			TEXT("Common"),
			SourceDescription.Name.ToString(),
			"",
			false,
			SourcePath,
			FMetaHumanImportDescription::DefaultDestinationPath,
			{},
			false,
			false,
			ZipReader,
			Report.Get()
		};

		if (TOptional<UObject*> Result = FMetaHumanImport::Get()->ImportMetaHuman(ImportParams))
		{
			MainObject = Result.GetValue();
		}
	}
	else
	{
		FAssetGroupImportDescription ImportParams{
			SourceDescription.Name.ToString(),
			FPaths::GetPath(InOuter->GetPathName()),
			FPaths::GetPath(SourceDescription.DependentPackages[0].ToString()),
			ZipReader,
			Report.Get()
		};

		if (SourceDescription.AssetType == EMetaHumanAssetType::Groom)
		{
			if (TOptional<UGroomAsset*> Result = FMetaHumanImport::Get()->ImportGroom(ImportParams))
			{
				MainObject = Result.GetValue();
			}
		}

		if (SourceDescription.AssetType == EMetaHumanAssetType::Clothing)
		{
			if (TOptional<USkeletalMesh*> Result = FMetaHumanImport::Get()->ImportLegacyClothing(ImportParams))
			{
				MainObject = Result.GetValue();
			}
		}
	}

	IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
	TArray<TSharedPtr<FImportResult>> ImportResults = {MakeShared<FImportResult>(Report, TStrongObjectPtr<UObject>(MainObject))};
	TSharedRef<SImportSummary> ReportView = SNew(UE::MetaHuman::SImportSummary).ImportResults(ImportResults);
	if (MainFrameModule.GetParentWindow().IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(ReportView, MainFrameModule.GetParentWindow().ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(ReportView);
	}

	return MainObject;
}

#undef LOCTEXT_NAMESPACE
