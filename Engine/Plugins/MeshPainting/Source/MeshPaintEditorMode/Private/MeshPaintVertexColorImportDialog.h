// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshPaintVertexColorImport.h"

class UImportVertexColorOptions;
class UMeshComponent;

namespace UE::MeshPaintEditorMode
{
	/** Asks for a TGA file and the import options, then imports the file into the component's or its mesh's vertex colors. */
	void ImportVertexColorsFromTextureWithDialog(UMeshComponent* MeshComponent);

	/** The import parameters the options window collected. */
	UE::MeshPaintingCore::FMeshPaintVertexColorImportParams MakeVertexColorImportParams(UImportVertexColorOptions const& InOptions);
}
