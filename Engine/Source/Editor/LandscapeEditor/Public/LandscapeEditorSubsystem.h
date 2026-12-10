// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/NameTypes.h"

#include "LandscapeEditorSubsystem.generated.h"

class ALandscape;
class ULandscapeLayerInfoObject;
class UMaterialInterface;

/**
 * Script API for editing landscapes in the editor world.
 * Edit layers and target (paint) layers are identified by name, which is unique within a landscape and compared case-insensitively.
 * Every function raises a script error (a Python RuntimeError) on invalid input instead of returning a status.
 * CreateLandscape and DeleteLandscape are one undo transaction each. A script that itself runs inside a transaction (editor scripting
 * tools may wrap a whole script in one) cannot undo until that transaction has ended; undo from the editor's Edit menu, or after the
 * script returns. The import functions open no transaction of their own.
 * Height and weight data is read and written through the landscape itself (GetEditLayerHeightData, SetEditLayerHeightData, ...).
 * The API is experimental: it may change or be removed in a later release without deprecation.
 */
UCLASS(MinimalAPI)
class UE_EXPERIMENTAL(6.0, "Script-facing landscape API; may change without deprecation.") ULandscapeEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Returns every loaded landscape (not streaming proxy) in the editor world. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape")
	LANDSCAPEEDITOR_API TArray<ALandscape*> GetLandscapes() const;

	/**
	 * Creates a flat landscape in the current level and returns it. It has one edit layer named "Layer" and one target layer, without
	 * layer info, per layer the material samples. It is created flat at InLocation.Z; heights are written afterwards.
	 * The merged landscape textures update over the following frames.
	 * The vertex resolution per axis is InComponentCount * InSectionsPerComponent * InQuadsPerSection + 1 (see the landscape's GetLoadedExtent).
	 * The usual layout is 63 quads per section and 1 section per component, so the resolution is 63 * InComponentCount + 1:
	 * 8 components give 505 vertices, 16 give 1009, 32 give 2017, 64 give 4033. Pick the layout from the resolution you want, not the other way round.
	 * @param InLocation					World-space centre of the landscape, in cm. The actor itself sits at the landscape's min XY corner.
	 * @param InRotation					Actor rotation. Usually zero; the landscape is laid out in its local XY plane.
	 * @param InScale						Actor scale. X and Y are the size of one quad in cm; Z sets the representable height range,
	 *									which is InLocation.Z - 256 * InScale.Z to InLocation.Z + 255.992 * InScale.Z (one step of InScale.Z / 128 below
	 *									+ 256); heights written outside it are clamped.
	 * @param InComponentCount			Components per axis, 1 to the Landscape project setting MaxComponents, with at most 8192 vertices per axis.
	 * @param InSectionsPerComponent		1 or 2.
	 * @param InQuadsPerSection			7, 15, 31, 63, 127 or 255.
	 * @param InMaterial					None uses the project's default landscape material, if any.
	 * @param InWorldPartitionGridSize	Components per streaming proxy per axis, 1 to 16, in a World Partition world. Ignored elsewhere.
	 *									In a World Partition world the landscape may have at most 16 components per axis (larger ones use regions, which are not supported here).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Create")
	LANDSCAPEEDITOR_API ALandscape* CreateLandscape(
		FVector InLocation,
		FRotator InRotation,
		FVector InScale,
		FIntPoint InComponentCount,
		int32 InSectionsPerComponent,
		int32 InQuadsPerSection,
		UMaterialInterface* InMaterial = nullptr,
		int32 InWorldPartitionGridSize = 2);

	/** Deletes the landscape actor and all of its streaming proxies. Raises if any part of a World Partition landscape is not loaded. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Create")
	LANDSCAPEEDITOR_API void DeleteLandscape(ALandscape* InLandscape);

	/**
	 * Analyses the material and returns the names of the landscape layers it samples, i.e. the target layers a landscape using it should have.
	 * The engine's visibility layer is never included.
	 * The landscape material itself is read and written through the landscape's LandscapeMaterial property, undoable inside a transaction.
	 * Changing it does not add or remove target layers; compare this list with the landscape's GetTargetLayerNames and add the new ones
	 * with its AddTargetLayer.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	static LANDSCAPEEDITOR_API TArray<FName> RetrieveTargetLayerNamesFromMaterial(UMaterialInterface* InMaterial);

	/**
	 * Creates a layer info asset named <InPaintLayerName>_LayerInfo and returns it. The asset is not saved; save it with EditorAssetLibrary.
	 * Its blend method comes from the Landscape project settings. Raises if the asset already exists.
	 * Assign it to a target layer of that name with the landscape's AddTargetLayer or SetTargetLayerInfo. Its settings (blend method,
	 * physical material, hardness, debug colour, ...) are read and written through the layer info's own getters and setters; the asset is
	 * shared by every landscape that uses it, and its setters mark it dirty without saving it.
	 * @param InFolderPath	Content folder such as "/Game/Landscape". Empty uses GetTargetLayerInfoDefaultFolder().
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API ULandscapeLayerInfoObject* CreateTargetLayerInfo(FName InPaintLayerName, const FString& InFolderPath = TEXT(""));

	/** Returns the folder the editor creates layer info assets in for the current level, e.g. "/Game/Maps/MyMap_sharedassets". */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API FString GetTargetLayerInfoDefaultFolder() const;

	/**
	 * Writes the heights stored on one edit layer to a 16-bit .png, .r16 or .raw file, one pixel per vertex of the region.
	 * The file holds stored values, 32768 + (Height - InLocation.Z) * 128 / InScale.Z, not centimetres. Its first row is the region's min Y row.
	 * Raises for an unknown or computed edit layer, a region that is not entirely inside the landscape and loaded, a relative path, an
	 * extension without a heightmap format, or a file that could not be written.
	 * @param InEditLayerName		Edit layer to export.
	 * @param InRegion			Vertices to export, in the coordinates the landscape's GetLoadedExtent describes. Min and Max are both exported.
	 * @param InFilePath			Absolute destination path; the extension picks the format. The folder is created if needed.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportEditLayerHeightmap(ALandscape* InLandscape, FName InEditLayerName, const FIntRect& InRegion, const FString& InFilePath);

	/**
	 * Writes the heights of the merged result of all edit layers to a file, as ExportEditLayerHeightmap does for one edit layer.
	 * A pending merge is run first, so the file is current right after a write.
	 * Raises as ExportEditLayerHeightmap, and without rendering (commandlet or -NullRHI).
	 * @param InRegion			Vertices to export, in the coordinates the landscape's GetLoadedExtent describes.
	 * @param InFilePath			Absolute destination path; the extension picks the format. The folder is created if needed.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportMergedHeightmap(ALandscape* InLandscape, const FIntRect& InRegion, const FString& InFilePath);

	/**
	 * Writes one target layer's weights stored on one edit layer to an 8-bit .png, .r8 or .raw file (0 to 255), one pixel per vertex of
	 * the region.
	 * Raises as ExportEditLayerHeightmap, and if the target layer has no layer info.
	 * @param InEditLayerName		Edit layer to export.
	 * @param InTargetLayerName	Target layer, as listed by the landscape's GetTargetLayerNames.
	 * @param InRegion			Vertices to export, in the coordinates the landscape's GetLoadedExtent describes.
	 * @param InFilePath			Absolute destination path; the extension picks the format. The folder is created if needed.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportEditLayerWeightmap(ALandscape* InLandscape, FName InEditLayerName, FName InTargetLayerName, const FIntRect& InRegion,
		const FString& InFilePath);

	/**
	 * Writes one target layer's weights in the merged result of all edit layers to a file, as ExportEditLayerWeightmap does for one edit layer.
	 * A pending merge is run first.
	 * Raises as ExportEditLayerWeightmap, and without rendering (commandlet or -NullRHI).
	 * @param InTargetLayerName	Target layer, as listed by the landscape's GetTargetLayerNames.
	 * @param InRegion			Vertices to export, in the coordinates the landscape's GetLoadedExtent describes.
	 * @param InFilePath			Absolute destination path; the extension picks the format. The folder is created if needed.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportMergedWeightmap(ALandscape* InLandscape, FName InTargetLayerName, const FIntRect& InRegion, const FString& InFilePath);

	/**
	 * Replaces the heights of a region of one edit layer with a 16-bit .png, .r16 or .raw file holding stored values as
	 * ExportEditLayerHeightmap writes them. The merged result updates when the landscape ticks or on the next read of it.
	 * The write is not wrapped in a transaction; open one around the call to make it undoable.
	 * A non-square .r16 or .r8 file carries no size and cannot be imported.
	 * Raises for a missing or unreadable file, a relative path, an extension without a heightmap format, a file the format warns about
	 * without bInIgnoreWarnings (one that is not 16-bit greyscale), a size that differs from the region without bInResample, a locked or
	 * computed edit layer, or a region that is not entirely inside the landscape and loaded.
	 * @param InEditLayerName		Edit layer to write. The bottom edit layer holds the terrain height; any other adds to the edit layers below.
	 * @param InRegion			Vertices to write, in the coordinates the landscape's GetLoadedExtent describes. The file's first row goes to the
	 *							region's min Y row.
	 * @param InFilePath			Absolute path of one file, or of a tile set named with <x> and <y> in place of the tile numbers
	 *							(e.g. "D:/Terrain/tiles_x<x>_y<y>.png"), tile 0,0 at the min corner, all tiles the same size.
	 * @param bInResample			Resample the image to the size of the region when it differs, instead of raising.
	 * @param bInFlipY			Flip the rows of each file, for files whose first row is the max Y edge. Tiles keep their numbered positions.
	 * @param bInIgnoreWarnings	Import a file the format warns about, such as an 8-bit or colour image that it has to convert, instead of
	 *							raising. The warning is logged.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ImportHeightmap(ALandscape* InLandscape, FName InEditLayerName, const FIntRect& InRegion, const FString& InFilePath,
		bool bInResample = false, bool bInFlipY = false, bool bInIgnoreWarnings = false);

	/**
	 * Replaces one target layer's weights over a region of one edit layer with an 8-bit .png, .r8 or .raw file (0 to 255), or a tile set.
	 * The weights are stored as given and the other target layers keep theirs. The merged result updates when the landscape ticks or on the
	 * next read of it. The write is not wrapped in a transaction; open one around the call to make it undoable.
	 * Raises as ImportHeightmap (the format warns about a file that is not 8-bit greyscale), and if the target layer has no layer info.
	 * @param InEditLayerName		Edit layer to write.
	 * @param InTargetLayerName	Target layer, as listed by the landscape's GetTargetLayerNames.
	 * @param InRegion			Vertices to write, in the coordinates the landscape's GetLoadedExtent describes.
	 * @param InFilePath			Absolute path of one file, or of a tile set named with <x> and <y> in place of the tile numbers.
	 * @param bInResample			Resample the image to the size of the region when it differs, instead of raising.
	 * @param bInFlipY			Flip the rows of each file, for files whose first row is the max Y edge.
	 * @param bInIgnoreWarnings	Import a file the format warns about instead of raising. The warning is logged.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ImportWeightmap(ALandscape* InLandscape, FName InEditLayerName, FName InTargetLayerName, const FIntRect& InRegion, const FString& InFilePath,
		bool bInResample = false, bool bInFlipY = false, bool bInIgnoreWarnings = false);
};
