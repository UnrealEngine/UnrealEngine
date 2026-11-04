// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineBatchImportSettings.h"
#include "AnimGenOfflineBatchImporter.h"

UAnimGenOfflineBatchImporter* UAnimGenOfflineBatchImportSettings::GetImporter() const
{
	return Importer.Get();
}

void UAnimGenOfflineBatchImportSettings::SetImporter(UAnimGenOfflineBatchImporter* NewImporter)
{
	Importer = NewImporter;
}

bool UAnimGenOfflineBatchImportSettings::IsReadyToImport() const
{
	return Importer && Importer->IsReadyToImport();
}
