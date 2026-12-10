// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "MaterialBakeTool.generated.h"

class UMaterialInstanceConstant;
class UMaterialInterface;
class UMaterialBakeAsset;
class UObject;
class UTexture2D;

/** Where the baker puts the textures and material instances it creates. */
UENUM(meta = (PythonType))
enum class EMaterialBakeDestination : uint8
{
	/** Create or update assets under the bake asset's OutputPath and mark their packages dirty. */
	WriteAssets,
	/** Create new transient objects only. No packages are created, registered or dirtied. */
	InMemory
};

/** How to run a bake. */
USTRUCT(meta = (PythonType))
struct FMaterialBakeOptions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material Bake")
	EMaterialBakeDestination Destination = EMaterialBakeDestination::WriteAssets;

	/** Outer for the objects created in InMemory mode. Uses the transient package when null. */
	UPROPERTY(EditAnywhere, Category = "Material Bake")
	TObjectPtr<UObject> Outer = nullptr;

	/**
	 * Names of the entries to bake. Empty bakes every entry.
	 *
	 * Entries whose outputs the named entries use, in parameter overrides or target material values,
	 * are baked too.
	 */
	UPROPERTY(EditAnywhere, Category = "Material Bake")
	TArray<FName> EntryNames;

	/**
	 * Replacement source materials, keyed by entry name, used instead of the entry's Material for
	 * this bake only.
	 *
	 * They're validated the same way as the asset's own materials.
	 */
	UPROPERTY(EditAnywhere, Category = "Material Bake")
	TMap<FName, TObjectPtr<UMaterialInterface>> MaterialOverrides;
};

/**
 * Outputs and diagnostics from a bake.
 *
 * A failed bake may contain partial results; earlier asset changes are not rolled back.
 *
 * Keep GC-visible references to transient textures and material instances for as long as they
 * are needed.
 */
USTRUCT(meta = (PythonType))
struct FMaterialBakeResult
{
	GENERATED_BODY()

	/**
	 * True if validation passed and all outputs and target materials were created without a detected
	 * error.
	 *
	 * MaterialBaking can render a fallback without reporting an export shader failure here.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSuccess = false;

	/** Every texture produced, keyed by output name, including bTransient chain intermediates. */
	UPROPERTY(meta = (PythonReadOnly))
	TMap<FName, TObjectPtr<UTexture2D>> Textures;

	/** Every target material instance created, keyed by its name. */
	UPROPERTY(meta = (PythonReadOnly))
	TMap<FName, TObjectPtr<UMaterialInstanceConstant>> Materials;

	/** Validation and bake errors. Any error means bSuccess is false. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Errors;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Warnings;
};

/**
 * Synchronously bakes selected entries, their dependencies, and optional target material instances.
 *
 * Editor-only; call on the game thread.
 *
 * Source materials must retain their editor-only graphs.
 */
namespace UE::MaterialBakeTool
{
	/**
	 * Resolve selected entries and their transitive texture dependencies in asset order. Empty
	 * EntryNames selects all entries.
	 *
	 * Does not validate materials or output settings.
	 *
	 * Returns false for unknown selections or ambiguous names; clears OutRequiredEntryNames and
	 * fills OutErrors.
	 */
	MATERIALBAKETOOL_API bool GetRequiredEntryNames(const UMaterialBakeAsset& Asset, TConstArrayView<FName> EntryNames, TArray<FName>& OutRequiredEntryNames, TArray<FString>& OutErrors);

	/** Bake the entries of Asset selected by Options and return what was produced. */
	MATERIALBAKETOOL_API FMaterialBakeResult BakeAsset(const UMaterialBakeAsset& Asset, const FMaterialBakeOptions& Options);

	/**
	 * Bake every entry in Asset, writing assets.
	 *
	 * Returns true if all entries baked without error.
	 */
	MATERIALBAKETOOL_API bool BakeAsset(UMaterialBakeAsset* Asset);
}
