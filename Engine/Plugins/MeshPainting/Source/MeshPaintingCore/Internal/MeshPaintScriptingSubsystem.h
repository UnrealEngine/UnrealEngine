// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "MeshPaintCore.h"

#include "MeshPaintScriptingSubsystem.generated.h"

class UMeshComponent;

/**
 * Mesh painting for Python, independent of the mesh paint mode and the editor selection.
 * Python: unreal.get_editor_subsystem(unreal.MeshPaintScriptingSubsystem).
 * Typical use: trace rays to find surface points, turn the hits into dabs, paint a stroke, then sample to verify.
 * Invalid arguments raise a Python error.
 */
UCLASS(MinimalAPI)
class UMeshPaintScriptingSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Paints the dabs in order onto the components, as one undoable transaction.
	 * @return The number of components that received paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	int32 PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs);

	/**
	 * Traces rays from RayStarts[i] to RayEnds[i] against the paint geometry of the components.
	 * @return One hit per ray. Use the hit location and normal to place dabs.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	TArray<FMeshPaintTraceHit> TraceForPaint(const TArray<UMeshComponent*>& Components, const TArray<FVector>& RayStarts, const TArray<FVector>& RayEnds) const;

	/**
	 * Reads the painted value at the surface point of the components closest to each location.
	 * @param MaxDistance	How far from each location to search for a surface.
	 * @param LODIndex		Vertex color LOD to read. Texture targets always use LOD 0.
	 * @return One sample per location.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	TArray<FMeshPaintSample> SamplePaint(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const TArray<FVector>& Locations, float MaxDistance = 10.0f, int32 LODIndex = 0) const;

	/**
	 * Adds a mesh paint texture to the static mesh components that support texture color painting and don't have one, as one undoable transaction.
	 * @return The number of textures created.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	int32 AddMeshPaintTextures(const TArray<UMeshComponent*>& Components);
};
