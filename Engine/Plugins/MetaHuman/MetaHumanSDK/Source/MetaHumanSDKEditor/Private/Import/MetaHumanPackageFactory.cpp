// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanPackageFactory.h"

#include "Import/MetaHumanImport.h"
#include "Import/MetaHumanImportLayout.h"
#include "Import/MetaHumanImportPreflight.h"
#include "MetaHumanAssetReport.h"
#include "MetaHumanSDKEditor.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "UI/SImportSummary.h"

#include "EngineAnalytics.h"
#include "Engine/Texture.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "GroomBindingAsset.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IMainFrameModule.h"
#include "JsonObjectConverter.h"
#include "Logging/StructuredLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanPackageFactory)

#define LOCTEXT_NAMESPACE "MetaHumanPackageFactory"

namespace
{
void ShowImportSummary(const TArray<TSharedPtr<UE::MetaHuman::FImportResult>>& ImportResults)
{
	if (FSlateApplication::IsInitialized())
	{
		IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
		TSharedRef<UE::MetaHuman::SImportSummary> ReportView = SNew(UE::MetaHuman::SImportSummary).ImportResults(ImportResults);

		if (MainFrameModule.GetParentWindow().IsValid())
		{
			FSlateApplication::Get().AddWindowAsNativeChild(ReportView, MainFrameModule.GetParentWindow().ToSharedRef());
		}
		else
		{
			FSlateApplication::Get().AddWindow(ReportView);
		}
	}
}
}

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

UObject* UMetaHumanPackageFactory::ImportObject(UClass* InClass, UObject* InOuter, FName InName, EObjectFlags Flags, const FString& Filename, const TCHAR* Parms, bool& OutCanceled)
{
	using namespace UE::MetaHuman;
	AdditionalImportedObjects.Empty();
	MainObject = nullptr;

	if (!IsValid(InOuter))
	{
		UE_LOGFMT(LogMetaHumanSDK, Error, "The import destination provided is not valid");
		return nullptr;
	}

	TStrongObjectPtr<UObject> Destination(InOuter);

	// Read the manifest from the archive
	TSharedPtr<FZipArchiveReader> ZipReader = ImportPolicy::OpenArchive(Filename);

	if (!ZipReader)
	{
		UE_LOGFMT(LogMetaHumanSDK, Error, "Can not open the requested archive file {Filename}", Filename);
		return nullptr;
	}

	TStrongObjectPtr<UMetaHumanAssetReport> PreflightReport(NewObject<UMetaHumanAssetReport>());
	const TSharedPtr<const FValidatedImportPlan> Plan = FValidatedImportPlan::Create(
		ZipReader,
		FPaths::GetPath(Destination->GetPathName()),
		false,
		PreflightReport.Get());
	if (!Plan)
	{
		ShowImportSummary({MakeShared<FImportResult>(PreflightReport, TStrongObjectPtr<UObject>(nullptr))});
		OutCanceled = true;
		return nullptr;
	}
	TArray<TSharedPtr<FImportResult>> ImportResults;

	bool bIsFirst = true;
	for (const FValidatedImportItem& Item : Plan->GetItems())
	{
		const FString& FileRoot = Item.FileRoot;
		UObject* CurrentObject = nullptr;
		const FImportManifest& SourceDescription = Item.Manifest;
		TStrongObjectPtr<UMetaHumanAssetReport> Report(NewObject<UMetaHumanAssetReport>());
		ON_SCOPE_EXIT
		{
			ImportResults.Add({MakeShared<FImportResult>(Report, TStrongObjectPtr<UObject>(CurrentObject))});
		};

		if (bIsFirst)
		{
			// A target-less summary row reads as a failure, so accepted preflight warnings travel with the first item instead.
			for (const FMetaHumanAssetReportItem& Warning : PreflightReport->Warnings)
			{
				Report->AddWarning(Warning);
			}

			AnalyticsEvent(TEXT("ArchiveImport"), {
								{TEXT("AssetType"), UEnum::GetDisplayValueAsText(SourceDescription.AssetType).ToString()},
								{TEXT("NumAssets"), Plan->GetItems().Num()},
							});
		}
		bIsFirst = false;

		if (SourceDescription.Details.NumSubstrateMaterials != 0 && !Substrate::IsSubstrateEnabled())
		{
			Report->AddWarning({LOCTEXT("SubstrateNotEnabled", "This package uses Substrate materials, however the current project does not have Substrate material support enabled. Please enable Substrate material support in the project settings, otherwise some materials will not display correctly.")});
		}

		if (SourceDescription.Details.NumVirtualTextures != 0 && !UTexture::IsVirtualTexturingEnabled())
		{
			Report->AddWarning({LOCTEXT("VirtualTexturesNotEnabled", "This package uses Virtual Textures, however the current project does not have Virtual Texture support enabled. Please enable Virtual Texture support in the project settings, otherwise some textures may not display correctly.")});
		}

		if (SourceDescription.AssetType == EMetaHumanAssetType::CharacterAssembly)
		{
			check(FileRoot.IsEmpty()); // Multi asset MH Archives not supported
			const FString SourcePath = ImportLayout::GetArchiveSourceRootPath(SourceDescription.AssetType, SourceDescription.DependentPackages[0]);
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
				Report.Get(),
				SourceDescription.PackageRedirects
			};

			if (TOptional<UObject*> Result = FMetaHumanImport::Get()->ImportMetaHuman(ImportParams))
			{
				CurrentObject = Result.GetValue();
			}
		}
		else
		{
			FAssetGroupImportDescription ImportParams{
				SourceDescription.Name.ToString(),
				FPaths::GetPath(Destination->GetPathName()),
				ImportLayout::GetArchiveSourceRootPath(SourceDescription.AssetType, SourceDescription.DependentPackages[0]),
				{ZipReader, FileRoot},
				Report.Get(),
				SourceDescription.PackageRedirects
			};

			if (TOptional<UObject*> Result = FMetaHumanImport::Get()->ImportAssetGroup(ImportParams))
			{
				CurrentObject = Result.GetValue();
			}
		}

		if (!CurrentObject)
		{
			continue;
		}
		if (!MainObject)
		{
			MainObject = CurrentObject;
		}
		else
		{
			AdditionalImportedObjects.Add(CurrentObject);
		}
	}

	ShowImportSummary(ImportResults);

	if (!MainObject)
	{
		OutCanceled = true;
	}

	return MainObject;
}

void UMetaHumanPackageFactory::CleanUp()
{
	if (MainObject)
	{
		// AssetCreated will set PKG_NewlyCreated on the package, but that may not actually be correct. Unset it if there is a file on disk.
		UPackage* ResultPackage = MainObject->GetPackage();
		if (IsValid(ResultPackage) && ResultPackage->HasAnyPackageFlags(PKG_NewlyCreated) && FPackageName::DoesPackageExist(ResultPackage->GetName()))
		{
			ResultPackage->ClearPackageFlags(PKG_NewlyCreated);
		}
	}
	MainObject = nullptr;
	Super::CleanUp();
}

bool UMetaHumanPackageFactory::DoesSupportClass(UClass* Class)
{
	// This is used to tell if we can support updating a class in-place. The alternative is for object tools to delete
	// the asset before we replace it. As we do handle unloading and reloading objects and can cope with situations like
	// being referenced by a wardrobe item, we do want to do an in-place overwrite and we do want to handle it ourselves
	// so always return true.
	return true;
}

#undef LOCTEXT_NAMESPACE
