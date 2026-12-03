// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "MeshPaintingCoreTypes.h"
#include "Templates/Function.h"

class IMeshPaintComponentAdapter;
class UMeshComponent;
class UObject;
class UStaticMeshComponent;
class UTexture;
class UTexture2D;

namespace UE::MeshPaintingCore
{
	/** Largest source width or height of a texture asset the V2 backends paint. */
	inline constexpr int32 GMaxTextureAssetPaintSize = 8192;

	enum class ETextureAssetPaintSupport : uint8
	{
		Paintable,
		NoTexture,
		NoSource,
		/** More than one block, layer or slice. */
		UnsupportedLayout,
		NormalMap,
		/** Source width or height above GMaxTextureAssetPaintSize. */
		TooLarge,
	};

	/** Whether the V2 backends can paint a texture asset, and why not. HDR and 16 bit sources are paintable. */
	MESHPAINTINGCORE_API ETextureAssetPaintSupport GetTextureAssetPaintSupport(UTexture2D const* InTexture);

	/** Why a texture can't be painted, for the user. Empty for Paintable. */
	MESHPAINTINGCORE_API FText GetTextureAssetPaintSupportText(const ETextureAssetPaintSupport InSupport);

	/** Consecutive triangles of a mesh. */
	struct FMeshPaintTriangleRange
	{
		int32 FirstTriangle = 0;
		int32 NumTriangles = 0;

		bool operator==(FMeshPaintTriangleRange const& InOther) const
		{
			return FirstTriangle == InOther.FirstTriangle && NumTriangles == InOther.NumTriangles;
		}
	};

	/** The sections of a mesh LOD that sample a texture. */
	struct FMeshPaintTextureSections
	{
		/** Ascending. */
		TArray<int32> SectionIndices;
		/** Into the triangles of the LOD 0 paint adapter. Ascending, not overlapping. */
		TArray<FMeshPaintTriangleRange> TriangleRanges;
		/** Every section of the LOD is listed. */
		bool bAllSections = false;

		MESHPAINTINGCORE_API bool ContainsTriangle(const int32 InTriangleIndex) const;

		/** Whether the triangle takes paint: any triangle with bAllSections, otherwise one of TriangleRanges. */
		bool HasTriangle(const int32 InTriangleIndex) const
		{
			return bAllSections || ContainsTriangle(InTriangleIndex);
		}
	};

	/** Material slots of the component whose material samples the texture. Appends, without duplicates. */
	MESHPAINTINGCORE_API void FindMaterialIndicesSamplingTexture(UMeshComponent const* InComponent, UTexture const* InTexture, TArray<int32>& InOutMaterialIndices);

	/** Sections of a static mesh LOD that use one of the material slots. LOD 0 reads the full detail duplicate when there is one. */
	MESHPAINTINGCORE_API FMeshPaintTextureSections FindStaticMeshSections(UStaticMeshComponent const* InComponent, const int32 InLODIndex, TConstArrayView<int32> InMaterialIndices);

	/** LOD 0 sections of a static mesh component whose material samples the texture. Empty for other components. */
	MESHPAINTINGCORE_API FMeshPaintTextureSections FindSectionsSamplingTexture(UMeshComponent const* InComponent, UTexture const* InTexture, IMeshPaintComponentAdapter const* InAdapter = nullptr);

	/** The component if it shows its mesh as it is under one transform: a static mesh component that is not a spline or instanced one. Null otherwise. */
	MESHPAINTINGCORE_API UStaticMeshComponent* GetPlainStaticMeshComponent(UMeshComponent* InComponent);

	/**
	 * What a component's paint geometry belongs to: the component itself when its adapter paints geometry of its own (spline
	 * meshes deform the mesh, geometry collections are posed per component), else the source asset all its components share.
	 */
	MESHPAINTINGCORE_API UObject const* GetGeometrySource(UMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter);

	/** Tells two shapes of one geometry source apart: a hash of the adapter's positions, indices and UVs of the channel when the geometry is the component's own, else 0. */
	MESHPAINTINGCORE_API uint32 GetGeometryHash(IMeshPaintComponentAdapter const& InAdapter, const int32 InUVChannel);

	/** The textures a material slot samples, with the UV channel read from the material graph. The body of DefaultQueryPaintableTextures, with the suitability test passed in. */
	MESHPAINTINGCORE_API void QueryMaterialTextures(UMeshComponent const* InComponent, const int32 InMaterialIndex, TFunctionRef<bool(UTexture const*)> InIsSuitable, int32& OutDefaultIndex, TArray<FPaintableTexture>& InOutTextures);

	struct FTextureAssetChoices
	{
		TArray<FPaintableTexture> Textures;
		/** Index of the texture to select, INDEX_NONE when the list is empty. */
		int32 SelectedIndex = INDEX_NONE;
	};

	/** The texture assets every GPU paintable component of the list samples, and which one to select. InFindAdapter gives a component's LOD 0 adapter. */
	MESHPAINTINGCORE_API FTextureAssetChoices FindPaintableTextureAssets(TConstArrayView<UMeshComponent*> InComponents, TFunctionRef<IMeshPaintComponentAdapter const*(UMeshComponent*)> InFindAdapter,
		UTexture2D const* InCurrentTexture, const int32 InCurrentUVChannel);
}
