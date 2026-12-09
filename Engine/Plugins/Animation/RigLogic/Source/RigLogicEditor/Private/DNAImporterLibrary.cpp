// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNAImporterLibrary.h"
#include "DNAAssetImportFactory.h"
#include "DNAImporter.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNAImporterLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogDNAImporterLibrary, Log, All);

#define LOCTEXT_NAMESPACE "RigLogicEditor"

void UDNAImporterLibrary::ImportSkeletalMeshDNA(const FString& FileName, UObject* Mesh)
{
	// Clean the path if needed
	FString CleanedFileName = FileName.TrimStartAndEnd();
	FPaths::MakeStandardFilename(CleanedFileName);
	CleanedFileName = FPaths::ConvertRelativePathToFull(CleanedFileName);
          
	if(!IFileManager::Get().FileExists(*CleanedFileName))
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "DNA File doesn't exist.");
		return;
	}

	TObjectPtr<UDNAImporter> DNAImporter(NewObject<UDNAImporter>());

	if (!DNAImporter->ImportDNAAutomated(CleanedFileName, Cast<USkeletalMesh>(Mesh)))
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "Importing of DNA failed.");
	}

}

void UDNAImporterLibrary::ImportAndAttachDNA(const FString& FileName, USkeletalMesh* Mesh, bool bReplaceExisting)
{
	// Clean the path if needed
	FString CleanedFileName = FileName.TrimStartAndEnd();
	FPaths::MakeStandardFilename(CleanedFileName);
	CleanedFileName = FPaths::ConvertRelativePathToFull(CleanedFileName);

	if (!IFileManager::Get().FileExists(*CleanedFileName))
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "DNA File doesn't exist.");
		return;
	}

	TObjectPtr<UDNAImporter> DNAImporter(NewObject<UDNAImporter>());

	if (!DNAImporter->ImportDNAAutomated(CleanedFileName, Mesh, bReplaceExisting))
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "Importing of DNA failed.");
	}
}

void UDNAImporterLibrary::ExportDNA(UDNA* DNAToExport, const FString& FolderToExportTo)
{
	if (!DNAToExport)
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "DNA asset provided for export isn't valid.");
		return;
	}

	// Clean the folder path if needed
	FString CleanedFolder = FolderToExportTo.TrimStartAndEnd();
	FPaths::MakeStandardFilename(CleanedFolder);
	CleanedFolder = FPaths::ConvertRelativePathToFull(CleanedFolder);

	if (!IFileManager::Get().DirectoryExists(*CleanedFolder))
	{
		UE_LOGF(LogDNAImporterLibrary, Error, "Export folder doesn't exist.");
		return;
	}

	TObjectPtr<UDNAImporter> DNAImporter(NewObject<UDNAImporter>());
	DNAImporter->ExportDNA(DNAToExport, CleanedFolder);
}

#undef LOCTEXT_NAMESPACE
