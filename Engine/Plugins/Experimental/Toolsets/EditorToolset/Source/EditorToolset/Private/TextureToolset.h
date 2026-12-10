// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "TextureToolset.generated.h"

class UAsyncImportResult;
class UFactory;
class UTexture2D;
struct FImage;
struct FToolsetImage;

/**
 * Options for UTextureToolset::ImportFile. An option left unset keeps the setting of the
 * project's Interchange pipeline for the file's format, as an editor import does, except where
 * noted; only a set option overrides it.
 */
USTRUCT(meta = (PythonType))
struct FTextureImportOptions
{
	GENERATED_BODY()

	/**
	 * When true, a texture that looks like a normal map is imported as one, with its sRGB,
	 * compression and LOD group set to match. The heuristic misreads ordinary saturated colors,
	 * so unlike the project's setting, unset means false here.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bDetectNormalMapTexture;

	/**
	 * When true, the green channel of a normal map is inverted, for normal maps authored for the
	 * other convention. Used only when the texture is imported as a normal map.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bFlipNormalMapGreenChannel;

	/** When true, textures whose size is not a power of two are imported; when false, they are rejected. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bAllowNonPowerOfTwo;

	/** Overwrite an existing texture of the same name instead of failing. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bReplaceExisting = false;

	/** Save the imported asset; otherwise it is left unsaved. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bSave = false;
};

/**
 * Imports image files as Texture2D assets, reads texture dimensions and pixel data, and exports
 * Texture2D assets to PNG files on disk.
 */
UCLASS(BlueprintType, MinimalAPI)
class UTextureToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Imports an image file from disk as a Texture2D asset.
	 *
	 * Imports through Interchange with the project's import settings for the file's format, as
	 * an editor import does, changed only by the options that are set.
	 *
	 * @param FolderPath The content-browser folder to create the asset in.
	 * @param AssetName The name of the new asset.
	 * @param SourceFile The absolute path to the source image file on disk.
	 * @param Options The import options, including whether to replace an existing texture and save
	 *        the result. Each import setting left unset keeps the project's. See FTextureImportOptions.
	 * @return A pending result that completes with the assets the import produced (typically a
	 *         single Texture2D).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "TextureToolset")
	static UAsyncImportResult* ImportFile(
		const FString& FolderPath, const FString& AssetName, const FString& SourceFile,
		const FTextureImportOptions& Options = FTextureImportOptions());

	/**
	 * Returns the dimensions of a Texture2D in pixels.
	 * @param Texture The Texture2D to query.
	 * @return A vector whose X is the width and Y is the height, both in pixels.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "TextureToolset")
	static FIntPoint GetSize(UTexture2D* Texture);

	/**
	 * Reads a Texture and returns it as an image.
	 * @param Texture The Texture to read.
	 * @return A full-resolution image of the texture.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "TextureToolset")
	static FToolsetImage ReadTexture(UTexture2D* Texture);

	/**
	 * Exports a Texture to a PNG file on disk.
	 * @param Texture The Texture to export.
	 * @param FilePath The absolute path of the .png file to write.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "TextureToolset")
	static void ExportPng(UTexture2D* Texture, const FString& FilePath);

private:
	/**
	 * Checks whether rendering is available in this process (false with e.g. -nullrhi or on a
	 * dedicated server). Texture platform-data compilation and GPU readback both silently produce
	 * empty/zeroed results rather than erroring when rendering is unavailable, so callers that
	 * need either must check this first rather than trust the result they get back.
	 */
	static bool RequireCanRender();

	/**
	 * Reads a Texture's pixels into Image: from its editor-only source data (Texture->Source) when
	 * available, otherwise via a GPU readback.
	 * @return True if Image was populated.
	 */
	static bool GetImage(UTexture2D* Texture, FImage& OutImage);

	/**
	 * Whether the texture's editor-only source data (Texture->Source) is present.
	 *
	 * Defaults to invalid when the tag can't be read (e.g. GetTagValues returns an empty map
	 * during PIE), since that's the safe direction: it routes to the GPU-readback path instead
	 * of Texture->Source, which fails outright when it's missing.
	 */
	static bool HasValidSource(const UTexture2D* Texture);

	/**
	 * Reads a Texture's pixels via its compiled GPU resource, bypassing Source.
	 *
	 * Used when Source is unavailable (e.g. cooked-only content): draws the texture into a
	 * same-sized render target - the same mechanism the Texture Editor's own preview uses - and
	 * reads that back.
	 * @return True if Image was populated.
	 */
	static bool GetImageFromGpu(UTexture2D* Texture, FImage& OutImage);

	friend class FTextureToolsetSpec;
};
