// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPackageFactory.h"

#include "Import/MetaHumanImport.h"
#include "MetaHumanAssetReport.h"
#include "MetaHumanSDKEditor.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "UI/SImportSummary.h"

#include "FileUtilities/ZipArchiveReader.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "GroomBindingAsset.h"
#include "HAL/PlatformFileManager.h"
#include "JsonObjectConverter.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "MetaHumanPackageFactory"

UMetaHumanPackageFactory::UMetaHumanPackageFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bCreateNew = false;
	bEditorImport = true;
	bEditAfterNew = false;
	bText = false;
	SupportedClass = UObject::StaticClass();
	Formats.Add(TEXT("mhpkg;MetaHuman Package file"));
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
	if(!IsValid(InOuter))
	{
		UE_LOGFMT(LogMetaHumanSDK, Error, "The import destination provided is not valid");
		return nullptr;
	}

	TStrongObjectPtr<UObject> Destination(InOuter);

	// Read the manifest from the archive
	IFileHandle* ArchiveFile = FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Filename);

	if (!ArchiveFile)
	{
		UE_LOGFMT(LogMetaHumanSDK, Error, "Can not open the requested archive file {0}", Filename);
	}

	TSharedPtr<FZipArchiveReader> ZipReader = MakeShared<FZipArchiveReader>(ArchiveFile);
	TArray<uint8> FileContents;
	FMetaHumanMultiArchiveDescription ArchiveContents;

	if (ZipReader->TryReadFile(TEXT("ArchiveContents.json"), FileContents))
	{
		FString ReadData(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));
		FJsonObjectConverter::JsonObjectStringToUStruct(ReadData, &ArchiveContents);
	}
	else
	{
		ArchiveContents.ContainedArchives.Add(TEXT(""));
	}

	UObject* MainObject = nullptr;
	TArray<TSharedPtr<FImportResult>> ImportResults;
	for( const FString& FileRoot: ArchiveContents.ContainedArchives)
	{
		FMetaHumanAssetDescription SourceDescription;
		if(ZipReader->TryReadFile(FileRoot / TEXT("Manifest.json"), FileContents))
		{
			FString ReadData(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));
			FJsonObjectConverter::JsonObjectStringToUStruct(ReadData, &SourceDescription);
		}
		TStrongObjectPtr<UMetaHumanAssetReport> Report(NewObject<UMetaHumanAssetReport>());
		if (SourceDescription.AssetType == EMetaHumanAssetType::CharacterAssembly)
		{
			check(FileRoot.IsEmpty()); // Multi asset MH Archives not supported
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
				FPaths::GetPath(Destination->GetPathName()),
				FPaths::GetPath(SourceDescription.DependentPackages[0].ToString()),
				{ZipReader, FileRoot},
				Report.Get()
			};

			if (TOptional<UObject*> Result = FMetaHumanImport::Get()->ImportAssetGroup(ImportParams))
			{
				MainObject = Result.GetValue();
			}
		}
		ImportResults.Add({MakeShared<FImportResult>(Report, TStrongObjectPtr<UObject>(MainObject))});
	}

	if (ArchiveContents.ContainedArchives.IsEmpty())
	{
		// We didn't find anything to import
		TStrongObjectPtr<UMetaHumanAssetReport> Report(NewObject<UMetaHumanAssetReport>());
		Report->AddError({LOCTEXT("MissingItems","The package does not contain any importable items.")});
		ImportResults.Add({MakeShared<FImportResult>(Report, TStrongObjectPtr<UObject>(MainObject))});
	}

	IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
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
