// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/IntPoint.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

#include "LandscapeEditorSubsystem.generated.h"

class ALandscape;
class ULandscapeEditLayerBase;
class ULandscapeLayerInfoObject;
class UMaterialInterface;

/**
 * Script API for editing landscapes in the editor world.
 * Edit layers and target (paint) layers are identified by name, which is unique within a landscape and compared case-insensitively.
 * Every function raises a script error (a Python RuntimeError) on invalid input instead of returning a status.
 * Every write is one undo transaction. A script that itself runs inside a transaction (editor scripting tools may wrap a whole script
 * in one) cannot undo until that transaction has ended; undo from the editor's Edit menu, or after the script returns.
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
	 * layer info, per layer the material samples. It is created flat at Location.Z; heights are written afterwards.
	 * The merged landscape textures update over the following frames.
	 * The vertex resolution per axis is ComponentCount * SectionsPerComponent * QuadsPerSection + 1 (see GetLandscapeResolution).
	 * The usual layout is 63 quads per section and 1 section per component, so the resolution is 63 * ComponentCount + 1:
	 * 8 components give 505 vertices, 16 give 1009, 32 give 2017, 64 give 4033. Pick the layout from the resolution you want, not the other way round.
	 * @param Location					World-space centre of the landscape, in cm. The actor itself sits at the landscape's min XY corner.
	 * @param Rotation					Actor rotation. Usually zero; the landscape is laid out in its local XY plane.
	 * @param Scale						Actor scale. X and Y are the size of one quad in cm; Z sets the representable height range,
	 *									which is Location.Z - 256 * Scale.Z to Location.Z + 256 * Scale.Z; heights written outside it are clamped.
	 * @param ComponentCount			Components per axis, 1 to the Landscape project setting MaxComponents, with at most 8192 vertices per axis.
	 * @param SectionsPerComponent		1 or 2.
	 * @param QuadsPerSection			7, 15, 31, 63, 127 or 255.
	 * @param Material					None uses the project's default landscape material, if any.
	 * @param WorldPartitionGridSize	Components per streaming proxy per axis, 1 to 16, in a World Partition world. Ignored elsewhere.
	 *									In a World Partition world the landscape may have at most 16 components per axis (larger ones use regions, which are not supported here).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Create")
	LANDSCAPEEDITOR_API ALandscape* CreateLandscape(
		FVector Location,
		FRotator Rotation,
		FVector Scale,
		FIntPoint ComponentCount,
		int32 SectionsPerComponent,
		int32 QuadsPerSection,
		UMaterialInterface* Material = nullptr,
		int32 WorldPartitionGridSize = 2);

	/** Deletes the landscape actor and all of its streaming proxies. Raises if any part of a World Partition landscape is not loaded. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Create")
	LANDSCAPEEDITOR_API void DeleteLandscape(ALandscape* Landscape);

	/**
	 * Returns the number of loaded components per axis.
	 * Quads per component follow from the resolution: (GetLandscapeResolution - 1) / GetLandscapeComponentCount. The world-space bounds of the
	 * loaded components come from ALandscape::GetLoadedBounds (landscape.get_loaded_bounds()).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape")
	LANDSCAPEEDITOR_API FIntPoint GetLandscapeComponentCount(ALandscape* Landscape) const;

	/** Returns the vertex resolution per axis of the loaded components. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape")
	LANDSCAPEEDITOR_API FIntPoint GetLandscapeResolution(ALandscape* Landscape) const;

	/**
	 * Analyses the material and returns the names of the landscape layers it samples, i.e. the target layers a landscape using it should have.
	 * The engine's visibility layer is never included.
	 * The landscape material itself is read and written through ALandscapeProxy::LandscapeMaterial (landscape.landscape_material in Python), undoable
	 * inside a transaction. Changing it does not add or remove target layers; compare this list with GetTargetLayerNames and call AddTargetLayer for new ones.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	static LANDSCAPEEDITOR_API TArray<FName> RetrieveTargetLayerNamesFromMaterial(UMaterialInterface* Material);

	/** Returns the names of the landscape's target (paint) layers. The engine's visibility layer is not included. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API TArray<FName> GetTargetLayerNames(ALandscape* Landscape) const;

	/**
	 * Adds a target layer. Weight data can only be written once the target layer has a layer info (see SetTargetLayerInfo).
	 * @param LayerInfo		None, or a layer info whose layer name is PaintLayerName and that no other target layer of this landscape uses.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API void AddTargetLayer(ALandscape* Landscape, FName PaintLayerName, ULandscapeLayerInfoObject* LayerInfo = nullptr);

	/** Removes a target layer and deletes its weight data from every edit layer. Raises if any part of a World Partition landscape is not loaded. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API void RemoveTargetLayer(ALandscape* Landscape, FName PaintLayerName);

	/**
	 * Returns the target layer's layer info, or None when it has none yet.
	 * Its settings (blend method, physical material, hardness, debug colour, ...) are read and written through the layer info's own
	 * get_/set_ functions; the asset is shared by every landscape that uses it, and its setters mark it dirty without saving it.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API ULandscapeLayerInfoObject* GetTargetLayerInfo(ALandscape* Landscape, FName PaintLayerName) const;

	/**
	 * Assigns a layer info to a target layer, moving the existing weight data to it. None clears the assignment and deletes the weight data.
	 * Raises if any part of a World Partition landscape is not loaded and the target layer has weight data to move.
	 * @param LayerInfo		A layer info whose layer name is PaintLayerName and that no other target layer of this landscape uses.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API void SetTargetLayerInfo(ALandscape* Landscape, FName PaintLayerName, ULandscapeLayerInfoObject* LayerInfo);

	/**
	 * Creates a layer info asset named <PaintLayerName>_LayerInfo and returns it. The asset is not saved; save it with EditorAssetLibrary.
	 * Its blend method comes from the Landscape project settings. Raises if the asset already exists.
	 * @param FolderPath	Content folder such as "/Game/Landscape". Empty uses GetTargetLayerInfoDefaultFolder().
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API ULandscapeLayerInfoObject* CreateTargetLayerInfo(FName PaintLayerName, const FString& FolderPath = TEXT(""));

	/** Returns the folder the editor creates layer info assets in for the current level, e.g. "/Game/Maps/MyMap_sharedassets". */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|TargetLayers")
	LANDSCAPEEDITOR_API FString GetTargetLayerInfoDefaultFolder() const;

	/**
	 * Writes the heights of an edit layer, or of the merged result, to a 16-bit .png, .r16 or .raw file.
	 * The file holds stored values, 32768 + (Height - Location.Z) * 128 / Scale.Z, not centimetres. Only loaded components are written;
	 * unloaded streaming proxies are skipped without an error. A pending merge is run first (see GetHeightmapData).
	 * Raises for an extension without a heightmap format, a file that could not be written, a tiled export outside World Partition, or a
	 * merged export without rendering.
	 * @param EditLayerName		Edit layer to export, or empty ("" or "None" from Python) for the merged result.
	 * @param FilePath			Destination; the extension picks the format. The folder is created if needed.
	 * @param bSingleFile		False writes one file per streaming proxy, <file>_x<N>_y<M>.<ext> with N, M in proxy grid units from the min corner, as the
	 *							Import/Export tool does; it needs a World Partition landscape. A tile holds its proxy's quads: the row and column shared with
	 *							the next proxy belong to that proxy's file, and the landscape's last row and column are not written.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportHeightmapToFile(ALandscape* Landscape, FName EditLayerName, const FString& FilePath, bool bSingleFile = true);

	/**
	 * Writes one target layer's weights on an edit layer, or in the merged result, to an 8-bit .png, .r8 or .raw file (0 to 255).
	 * Only loaded components are written. A pending merge is run first (see GetHeightmapData).
	 * Raises as ExportHeightmapToFile, and if the target layer has no layer info.
	 * @param EditLayerName		Edit layer to export, or empty ("" or "None" from Python) for the merged result.
	 * @param PaintLayerName	Target layer, as listed by GetTargetLayerNames.
	 * @param FilePath			Destination; the extension picks the format. The folder is created if needed.
	 * @param bSingleFile		False writes one file per streaming proxy, named and trimmed as ExportHeightmapToFile describes.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ExportWeightmapToFile(ALandscape* Landscape, FName EditLayerName, FName PaintLayerName, const FString& FilePath, bool bSingleFile = true);

	/**
	 * Replaces an edit layer's heights with a 16-bit .png, .r16 or .raw file holding stored values as ExportHeightmapToFile writes them.
	 * The merged result updates when the landscape ticks or on the next merged read. A single-file export imports exactly; the tiles of a
	 * per-proxy export are one row and column short and only import with bResample, which is not exact. A non-square .r16 or .r8 file carries
	 * no size and cannot be imported.
	 * Raises for a missing or unreadable file, an extension without a heightmap format, a size mismatch without bResample, a locked or computed
	 * edit layer, or a World Partition landscape with unloaded streaming proxies.
	 * @param EditLayerName		Edit layer to write; see GetHeightmapData for the meaning of heights on edit layers above the bottom one.
	 * @param FilePath			One file, or a tile set named with <x> and <y> in place of the tile numbers (e.g. "D:/Terrain/tiles_x<x>_y<y>.png"),
	 *							tile 0,0 at the min corner, all tiles the same size.
	 * @param bResample			Resample the image to the resolution of the loaded components (GetLandscapeResolution) when it differs, instead of raising.
	 * @param bFlipY			Flip the rows of each file, for files whose first row is the landscape's max Y edge. Tiles keep their numbered positions.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ImportHeightmapFromFile(ALandscape* Landscape, FName EditLayerName, const FString& FilePath, bool bResample = false, bool bFlipY = false);

	/**
	 * Replaces one target layer's weights on an edit layer with an 8-bit .png, .r8 or .raw file (0 to 255), or a tile set.
	 * The weights are stored as given; see SetWeightmapData for blending. The merged result updates when the landscape ticks or on the next
	 * merged read.
	 * Raises as ImportHeightmapFromFile, and if the target layer has no layer info.
	 * @param EditLayerName		Edit layer to write.
	 * @param PaintLayerName	Target layer, as listed by GetTargetLayerNames.
	 * @param FilePath			One file, or a tile set named with <x> and <y> in place of the tile numbers, as ImportHeightmapFromFile describes.
	 * @param bResample			Resample the image to the resolution of the loaded components (GetLandscapeResolution) when it differs, instead of raising.
	 * @param bFlipY			Flip the rows of each file, for files whose first row is the landscape's max Y edge.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Files")
	LANDSCAPEEDITOR_API void ImportWeightmapFromFile(ALandscape* Landscape, FName EditLayerName, FName PaintLayerName, const FString& FilePath, bool bResample = false, bool bFlipY = false);

	/**
	 * Returns the heights of an edit layer, or of the merged result, in world-space cm.
	 * Layout: one value per vertex of the loaded components, index = Y * Resolution.X + X, with Resolution from GetLandscapeResolution.
	 * Origin: vertex 0,0 is the loaded components' min vertex in landscape-local axes (the min corner of GetLoadedBounds when unrotated).
	 * Holes: vertices of deleted components read as Location.Z - 256 * Scale.Z (weight 0); writes ignore them.
	 * Edit layers: the bottom layer and the merged result hold the terrain height; on any other layer, Location.Z means no change
	 * and the layer adds (Height - Location.Z) to the layers below.
	 * Merged result: a pending merge is run first, so it is current right after a write. It needs a rendering editor.
	 * Raises for a tilted landscape, a zero Z scale, an unloaded World Partition proxy, or a merged read in a commandlet or with -NullRHI.
	 * @param EditLayerName		Edit layer to read, or empty ("" or "None" from Python; Python None does not convert) for the merged result.
	 * @return Heights in cm, in the layout above.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Data")
	LANDSCAPEEDITOR_API TArray<double> GetHeightmapData(ALandscape* Landscape, FName EditLayerName) const;

	/**
	 * Replaces an edit layer's heights. The merged result updates when the landscape ticks or on the next merged read.
	 * Raises for a locked or computed edit layer, a tilted landscape or a zero Z scale, a wrong number of values, a NaN, or a World Partition
	 * landscape with unloaded streaming proxies.
	 * @param EditLayerName		Edit layer to write; see GetHeightmapData for the meaning of heights on edit layers above the bottom one.
	 * @param Heights			World-space cm, one per vertex in the layout GetHeightmapData returns. Stored in steps of Scale.Z / 128 cm and clamped to
	 *							the range documented on CreateLandscape.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Data")
	LANDSCAPEEDITOR_API void SetHeightmapData(ALandscape* Landscape, FName EditLayerName, const TArray<double>& Heights);

	/**
	 * Returns one target layer's weights on an edit layer, or in the merged result, 0 to 1, in the layout GetHeightmapData returns.
	 * Raises if the target layer has no layer info or any part of a World Partition landscape is not loaded; merged reads as GetHeightmapData.
	 * @param EditLayerName		Edit layer to read, or empty for the merged result.
	 * @param PaintLayerName	Target layer, as listed by GetTargetLayerNames.
	 * @return Weights 0 to 1, one per vertex.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Data")
	LANDSCAPEEDITOR_API TArray<float> GetWeightmapData(ALandscape* Landscape, FName EditLayerName, FName PaintLayerName) const;

	/**
	 * Replaces one target layer's weights on an edit layer. The edit layer stores the weights as given and the other target layers keep theirs;
	 * weight blending between target layers (the layer infos' blend methods) applies only to the merged result, so a layer that should replace
	 * others needs zeros written to them. The merged result updates when the landscape ticks or on the next merged read.
	 * Raises if the target layer has no layer info, for a locked or computed edit layer, a wrong number of values, a NaN, or a World Partition
	 * landscape with unloaded streaming proxies.
	 * @param EditLayerName		Edit layer to write.
	 * @param PaintLayerName	Target layer, as listed by GetTargetLayerNames.
	 * @param Weights			0 to 1, one per vertex in the layout GetHeightmapData returns; clamped and stored in 255 steps.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|Data")
	LANDSCAPEEDITOR_API void SetWeightmapData(ALandscape* Landscape, FName EditLayerName, FName PaintLayerName, const TArray<float>& Weights);

	/**
	 * Adds an edit layer and returns its name. The active edit layer does not change.
	 * @param EditLayerName			Name for the new edit layer; must not already exist. None uses the type's default name, made unique.
	 * @param EditLayerType			Non-abstract edit layer class. None creates a standard LandscapeEditLayer.
	 * @param EditLayerStackIndex	Stack position, 0 (bottom) to the current edit layer count (top). -1 adds it on top.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API FName CreateEditLayer(
		ALandscape* Landscape,
		FName EditLayerName = NAME_None,
		TSubclassOf<ULandscapeEditLayerBase> EditLayerType = nullptr,
		int32 EditLayerStackIndex = -1);

	/** Returns the names of all edit layers, from the bottom of the stack (index 0) to the top. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API TArray<FName> GetEditLayerNames(ALandscape* Landscape) const;

	/**
	 * Returns the edit layer's class, e.g. LandscapeEditLayer (standard) or LandscapeEditLayerSplines.
	 * It can be passed back as CreateEditLayer's EditLayerType.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API TSubclassOf<ULandscapeEditLayerBase> GetEditLayerType(ALandscape* Landscape, FName EditLayerName) const;

	/** Returns the edit layer's stack position. 0 is the bottom of the stack, merged first; the last index is the top, merged last. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API int32 GetEditLayerIndex(ALandscape* Landscape, FName EditLayerName) const;

	/** Renaming an edit layer to its current name does nothing; names are case-insensitive, so that includes a case-only change. Locked edit layers can't be renamed. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void RenameEditLayer(ALandscape* Landscape, FName EditLayerName, FName NewEditLayerName);

	/**
	 * Deletes an edit layer and its data. The last remaining edit layer and locked edit layers can't be deleted.
	 * If the deleted edit layer was active, the one below it (or the new bottom edit layer) becomes active.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void DeleteEditLayer(ALandscape* Landscape, FName EditLayerName);

	/**
	 * Moves an edit layer to NewEditLayerStackIndex (0 is the bottom), shifting the edit layers in between.
	 * Locked edit layers can't be moved. The same edit layer stays active.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void MoveEditLayer(ALandscape* Landscape, FName EditLayerName, int32 NewEditLayerStackIndex);

	/** Returns whether the edit layer contributes to the merged landscape. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API bool IsEditLayerVisible(ALandscape* Landscape, FName EditLayerName) const;

	/** Locked edit layers can't be shown or hidden. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void SetEditLayerVisible(ALandscape* Landscape, FName EditLayerName, bool bVisible);

	/**
	 * Returns whether the edit layer is locked against edits.
	 * Locked edit layers can't be renamed, moved, deleted, shown, hidden or have their alpha changed.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API bool IsEditLayerLocked(ALandscape* Landscape, FName EditLayerName) const;

	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void SetEditLayerLocked(ALandscape* Landscape, FName EditLayerName, bool bLocked);

	/** Returns whether the edit layer's type has a heightmap alpha. Splines edit layers don't. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API bool SupportsEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const;

	/** Returns the heightmap alpha, -1 to 1. Raises for edit layer types without one; check SupportsEditLayerHeightmapAlpha first. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API float GetEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const;

	/** @param Alpha	-1 to 1. Raises for locked edit layers and edit layer types without heightmap alpha. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void SetEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName, float Alpha);

	/** Returns whether the edit layer's type has a weightmap alpha. Splines edit layers don't. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API bool SupportsEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const;

	/** Returns the weightmap alpha, 0 to 1. Raises for edit layer types without one; check SupportsEditLayerWeightmapAlpha first. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API float GetEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const;

	/** @param Alpha	0 to 1. Raises for locked edit layers and edit layer types without weightmap alpha. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void SetEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName, float Alpha);

	/**
	 * Makes the edit layer the target of subsequent sculpt and paint operations in Landscape mode.
	 * Selection is editor UI state: this call creates no undo entry and does not dirty the level,
	 * although undoing another change to the landscape can restore the selection that change started from.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API void SetActiveEditLayer(ALandscape* Landscape, FName EditLayerName);

	/** Returns the name of the edit layer that sculpt and paint operations target. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape|EditLayers")
	LANDSCAPEEDITOR_API FName GetActiveEditLayer(ALandscape* Landscape) const;
};
