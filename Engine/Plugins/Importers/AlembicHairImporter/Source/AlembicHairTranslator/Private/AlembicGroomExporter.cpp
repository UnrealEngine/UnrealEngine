// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AlembicGroomExporter.h"

#include "GroomAlembicWriter.h"
#include "GroomAsset.h"
#include "GroomSettings.h"
#include "HairDescription.h"
#include "GroomAssetImportData.h"
#include "GroomImportOptions.h"

UAlembicGroomExporter::UAlembicGroomExporter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UGroomAsset::StaticClass();
	bText = false;
	PreferredFormatIndex = 0;
	FormatExtension.Add(TEXT("abc"));
	FormatDescription.Add(TEXT("Alembic hair strands file"));
}

bool UAlembicGroomExporter::ExportBinary(UObject* Object, const TCHAR* Type, FArchive& Ar, FFeedbackContext* Warn, int32 FileIndex, uint32 PortFlags)
{
	bool Out = false;
	if (UGroomAsset* GroomAsset = CastChecked<UGroomAsset>(Object))
	{
		FHairDescription HairDescription = GroomAsset->GetHairDescription();

		// Retrieve conversion settings used during import
		FGroomConversionSettings ConversionSettings;
		if (GroomAsset->AssetImportData)
		{
			if (const UGroomAssetImportData* ImporData = Cast<UGroomAssetImportData>(GroomAsset->AssetImportData))
			{
				ConversionSettings = ImporData->ImportOptions->ConversionSettings;
			}
		}

		// Alembic manages its own file IO, so the exporter writes directly to the target path rather than through the supplied archive (same pattern as the FBX exporters).
		Out = FGroomAlembicWriter::Export(HairDescription, UExporter::CurrentFilename, ConversionSettings);
	}
	return Out;
}
