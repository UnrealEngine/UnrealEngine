// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/NotNull.h"

#include "MetaHumanCharacterDCCExport.generated.h"

/**
 * Information about the exported MetaHuman.
 */
USTRUCT()
struct FMetaHumanExportDCCManifest
{
	GENERATED_BODY()
	UPROPERTY()
	FString MetaHumanName;
	UPROPERTY()
	FString ExportPluginVersion;
	UPROPERTY()
	FString ExportEngineVersion;
	UPROPERTY()
	FDateTime ExportedAt;
};

struct FMetaHumanCharacterEditorDCCExportParameters
{
	/**
	 * Full path to file on disk to store the archive with the DCC data. It should not be empty. 
	 */
	FString OutputFilePath;
	
	/**
	 * Whether or not to bake makeup in the face textures
	 */
	bool bBakeFaceMakeup = true;
};

struct FMetaHumanCharacterEditorDCCExport
{
	/**
	 * Generate an archive containing the MetaHuman assets for consumption in DCC tools. 
	 */
	static void ExportChracterForDCC(
		TNotNull<class UMetaHumanCharacter*> InMetaHumanCharacter,
		const FMetaHumanCharacterEditorDCCExportParameters& InExportParams);
};
