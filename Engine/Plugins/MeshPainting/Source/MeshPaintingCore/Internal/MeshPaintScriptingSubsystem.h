// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorSubsystem.h"
#include "MeshPaintCore.h"

#include "MeshPaintScriptingSubsystem.generated.h"

#define UE_API MESHPAINTINGCORE_API

class UMeshComponent;
class UTexture2D;

/**
 * Mesh painting for Python, independent of the mesh paint mode and the editor selection.
 * Python: unreal.get_editor_subsystem(unreal.MeshPaintScriptingSubsystem).
 * Typical use: trace rays to find surface points, turn the hits into dabs, paint a stroke, then sample to verify.
 * World channels are painted by world XY, with no component. Get the target from a channel set with get_world_channel_target.
 * Invalid arguments raise a Python error.
 */
UCLASS(MinimalAPI)
class UMeshPaintScriptingSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Paints the dabs in order onto the components, as one undoable transaction.
	 * @param Texture		The texture asset a TextureAsset target paints. Only the mesh sections whose material samples it take paint. None for the other targets.
	 * @param UVChannel		UV channel the texture of a TextureAsset target is mapped with.
	 * @param Description	Name of the undo transaction. Empty gives the default name.
	 * @return The number of components that received paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API int32 PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs, UTexture2D* Texture = nullptr, int32 UVChannel = 0, const FText& Description = FText::GetEmpty());

	/**
	 * Fills the components with the brush paint color at the brush strength, as one undoable transaction.
	 * The write mask of the brush applies. Texture, UVChannel and Description are as in PaintStroke.
	 * @return The number of components that received paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API int32 Fill(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, UTexture2D* Texture = nullptr, int32 UVChannel = 0, const FText& Description = FText::GetEmpty());

	UE_DEPRECATED(6.0, "Use PaintStroke with the TextureAsset target and the texture.")
	UFUNCTION(meta = (PythonCallable, DeprecatedFunction, DeprecationMessage = "Use paint_stroke with the TEXTURE_ASSET target and the texture."), Category = "MeshPainting")
	UE_API int32 PaintTextureStroke(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs);

	/**
	 * Traces rays from RayStarts[i] to RayEnds[i] against the paint geometry of the components.
	 * @return One hit per ray. Use the hit location and normal to place dabs.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	TArray<FMeshPaintTraceHit> TraceForPaint(const TArray<UMeshComponent*>& Components, const TArray<FVector>& RayStarts, const TArray<FVector>& RayEnds) const;

	/**
	 * Reads the painted value at the surface point of the components closest to each location.
	 * A texture that can't be painted, a normal map for example, is refused with a script error and no sample.
	 * @param MaxDistance	How far from each location to search for a surface.
	 * @param LODIndex		Vertex color LOD to read. Texture targets always use LOD 0.
	 * @param Texture		The texture asset a TextureAsset target reads. Only the mesh sections whose material samples it are searched. None for the other targets.
	 * @param UVChannel		UV channel the texture of a TextureAsset target is mapped with.
	 * @return One sample per location.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API TArray<FMeshPaintSample> SamplePaint(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const TArray<FVector>& Locations, float MaxDistance = 10.0f, int32 LODIndex = 0, UTexture2D* Texture = nullptr, int32 UVChannel = 0) const;

	UE_DEPRECATED(6.0, "Use SamplePaint with the TextureAsset target and the texture.")
	UFUNCTION(meta = (PythonCallable, DeprecatedFunction, DeprecationMessage = "Use sample_paint with the TEXTURE_ASSET target and the texture."), Category = "MeshPainting")
	UE_API TArray<FMeshPaintSample> SampleTexturePaint(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const TArray<FVector>& Locations, float MaxDistance = 10.0f) const;

	/**
	 * Adds a mesh paint texture to the static mesh components that support texture color painting and don't have one, as one undoable transaction.
	 * @return The number of textures created.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	int32 AddMeshPaintTextures(const TArray<UMeshComponent*>& Components);

	/**
	 * Paints the dabs in order onto a world channel, as one undoable transaction. Dabs are discs in world XY, Z is ignored.
	 * Each channel the target writes moves toward the matching component of the brush paint color, or of its erase color for a dab with bErase set.
	 * The write mask of the brush is ignored, the target decides it.
	 * @param bSmooth		Blur the channel under each dab instead of painting it.
	 * @param Description	Name of the undo transaction. Empty gives the default name.
	 * @return Whether a texel took paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API bool PaintWorldChannelStroke(const FMeshPaintWorldChannelTarget& Channel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs, bool bSmooth = false, const FText& Description = FText::GetEmpty());

	/**
	 * Sets the channels the target writes to Value over its whole clamp rect, as one undoable transaction. A Value of 0 clears them.
	 * @return Whether a texel took paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API bool FillWorldChannel(const FMeshPaintWorldChannelTarget& Channel, float Value = 1.0f, const FText& Description = FText::GetEmpty());

	/**
	 * Blurs the channels the target writes once over its whole clamp rect, by the brush strength times its flow, as one undoable transaction.
	 * @return Whether a texel took paint.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API bool SmoothWorldChannel(const FMeshPaintWorldChannelTarget& Channel, const FMeshPaintBrush& Brush, const FText& Description = FText::GetEmpty());

	/**
	 * Reads the world channel texture at the world XY of each location, all four color channels, linear.
	 * @return One sample per location. A location on a texel outside the clamp rect of the target, the texels the target paints, gives an invalid sample.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MeshPainting")
	UE_API TArray<FMeshPaintSample> SampleWorldChannel(const FMeshPaintWorldChannelTarget& Channel, const TArray<FVector>& Locations) const;
};

#undef UE_API
