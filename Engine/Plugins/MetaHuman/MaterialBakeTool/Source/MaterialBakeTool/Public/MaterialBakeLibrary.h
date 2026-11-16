// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "MaterialBakeTool.h"
#include "UObject/Object.h"
#include "MaterialBakeLibrary.generated.h"

class UMaterialBakeAsset;

/**
 * Scripting entry point for material baking.
 *
 * Exposed to Python only, as unreal.MaterialBakeLibrary.
 *
 * Example, baking an asset built in memory without creating any package:
 *
 *   asset = unreal.new_object(unreal.MaterialBakeAsset)
 *   ... fill in asset entries with set_editor_property ...
 *   options = unreal.MaterialBakeOptions()
 *   options.set_editor_property("destination", unreal.MaterialBakeDestination.IN_MEMORY)
 *   result = unreal.MaterialBakeLibrary.bake(asset, options)
 *   texture = result.textures["T_Roughness"]
 */
UCLASS(Abstract)
class UMaterialBakeLibrary : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Validate and bake the entries of Asset selected by Options.
	 *
	 * Nothing is baked if validation finds an error; the errors are in the result.
	 */
	UFUNCTION(meta = (PythonCallable))
	static FMaterialBakeResult Bake(const UMaterialBakeAsset* Asset, const FMaterialBakeOptions& Options);
};
