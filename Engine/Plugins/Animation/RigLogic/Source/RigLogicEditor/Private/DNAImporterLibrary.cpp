// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNAImporterLibrary.h"
#include "DNAAssetImportFactory.h"
#include "DNAImporter.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNAImporterLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogDNAImporterLibrary, Log, All);

#define LOCTEXT_NAMESPACE "RigLogicEditor"

void UDNAImporterLibrary::ImportSkeletalMeshDNA(const FString FileName, UObject* Mesh)
{
	// Clean the path if needed
	FString CleanedFileName = FileName.TrimStartAndEnd();

	// Convert to absolute if needed (relative to project dir)
	if (FPaths::IsRelative(CleanedFileName))
	{
		CleanedFileName = FPaths::ConvertRelativePathToFull(CleanedFileName);
	}

	FPaths::MakeStandardFilename(CleanedFileName);           
	FPaths::CollapseRelativeDirectories(CleanedFileName);    

	TStrongObjectPtr<UDNAImporter> DNAImporter(NewObject<UDNAImporter>());

	if (!DNAImporter->ImportDNAAutomated(CleanedFileName, Cast<USkeletalMesh>(Mesh)))
	{
		const FText Message = LOCTEXT("DNAImportFromSkeletalMeshMenuFail", "Importing of DNA failed");
		UE_LOG(LogDNAImporterLibrary, Error, TEXT("%s"), *Message.ToString());
	}

}

#undef LOCTEXT_NAMESPACE
