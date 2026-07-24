// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FHairDescription;
struct FGroomConversionSettings;

/**
 * Writes an FHairDescription out to an Alembic (.abc) file as a set of ICurves.
 */
class FGroomAlembicWriter
{
public:
	/**
	 * Export a hair description to an Alembic file on disk.
	 *
	 * @param HairDescription		The source hair description to export.
	 * @param Filename				Absolute path of the .abc file to write.
	 * @param ConversionSettings	Scale/rotation applied to positions on export (inverse of import).
	 * @return True if the file was written successfully.
	 */
	static bool Export(const FHairDescription& HairDescription, const FString& Filename, const FGroomConversionSettings& ConversionSettings);
};
