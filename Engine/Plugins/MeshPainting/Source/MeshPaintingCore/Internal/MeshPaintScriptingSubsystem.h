// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "MeshPaintCore.h"

#include "MeshPaintScriptingSubsystem.generated.h"

class UMeshComponent;
class UTexture2D;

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
	MESHPAINTINGCORE_API int32 PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs);

	/**
	 * Paints the dabs onto a texture asset sampled by the materials of the components, as one undoable transaction.
	 * Only the mesh sections whose material samples the texture take paint, mapped with UV channel UVChannel.
	 * @return The number of components that received paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	MESHPAINTINGCORE_API int32 PaintTextureStroke(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs);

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
	MESHPAINTINGCORE_API TArray<FMeshPaintSample> SamplePaint(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const TArray<FVector>& Locations, float MaxDistance = 10.0f, int32 LODIndex = 0) const;

	/**
	 * Reads a texture asset at the surface point of the components closest to each location.
	 * Only the mesh sections whose material samples the texture are searched, mapped with UV channel UVChannel.
	 * A texture that can't be painted, a normal map for example, is refused with a script error and no sample.
	 * @param MaxDistance	How far from each location to search for a surface.
	 * @return One sample per location.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	MESHPAINTINGCORE_API TArray<FMeshPaintSample> SampleTexturePaint(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const TArray<FVector>& Locations, float MaxDistance = 10.0f) const;

	/**
	 * Adds a mesh paint texture to the static mesh components that support texture color painting and don't have one, as one undoable transaction.
	 * @return The number of textures created.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	int32 AddMeshPaintTextures(const TArray<UMeshComponent*>& Components);
};
