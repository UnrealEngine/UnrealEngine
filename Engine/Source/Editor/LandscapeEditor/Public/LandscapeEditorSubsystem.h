// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

#include "LandscapeEditorSubsystem.generated.h"

class ALandscape;
class ULandscapeEditLayerBase;

UCLASS(MinimalAPI)
class UE_EXPERIMENTAL(6.0, "Script-facing landscape API; may change without deprecation.") ULandscapeEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Returns every loaded landscape (not streaming proxy) in the editor world. */
	UFUNCTION(meta = (PythonCallable), Category = "Landscape")
	LANDSCAPEEDITOR_API TArray<ALandscape*> GetLandscapes() const;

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
