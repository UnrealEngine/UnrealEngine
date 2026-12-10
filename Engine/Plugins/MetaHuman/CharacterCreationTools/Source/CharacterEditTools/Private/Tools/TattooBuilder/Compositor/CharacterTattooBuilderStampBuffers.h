// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"

class UCharacterTattooBuilderSurfaceData;
struct FCharacterTattooBuilderSkinSurface;

/**
 * Immutable per-surface geometry of the "GPU" stamp mode (FCharacterTattooBuilderCompositeStamp::SurfaceGeometry): reference (or
 * live) positions, reconciled unit normals and UV0 of one skin surface. The GPU compositor uploads it once and caches the buffers on
 * the render thread keyed by this object (shared by every stamp of the surface); the CPU compositor rasterises from it directly.
 */
struct FCharacterTattooBuilderStampSurfaceGeometry
{
	/** Geometry identity (FCharacterTattooBuilderSkinSurface::GeometryKey). */
	FString Key;
	/** 2 per vertex: (position.xyz, uv0.x), (unit normal.xyz, uv0.y); reference space, cm. */
	TArray<FVector4f> Vertices;
	/** 3 per triangle, into the vertices. */
	TArray<uint32> Indices;

	int32 GetNumVertices() const
	{
		return Vertices.Num() / 2;
	}
	int32 GetNumTriangles() const
	{
		return Indices.Num() / 3;
	}
	FVector3f GetPosition(int32 InVertex) const
	{
		const FVector4f& A = Vertices[InVertex * 2];
		return FVector3f(A.X, A.Y, A.Z);
	}
	FVector3f GetNormal(int32 InVertex) const
	{
		const FVector4f& B = Vertices[InVertex * 2 + 1];
		return FVector3f(B.X, B.Y, B.Z);
	}
	FVector2f GetUV(int32 InVertex) const
	{
		return FVector2f(Vertices[InVertex * 2].W, Vertices[InVertex * 2 + 1].W);
	}

	/** Validates (matching counts, indices in range, finite values) and packs. Null with OutError on invalid input. */
	static TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Create(const FString& InKey, TConstArrayView<FVector3f> InPositions,
		TConstArrayView<FVector3f> InUnitNormals, TConstArrayView<FVector2f> InUV0s, TConstArrayView<int32> InIndices, FText* OutError = nullptr);

	/** The geometry of a snapshot surface, cached per GeometryKey while referenced (game thread or any thread). */
	static TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> FindOrCreate(const FCharacterTattooBuilderSkinSurface& InSurface, FText* OutError = nullptr);
};

namespace UE::CharacterEditTools::Tattoo::Stamps
{
	/** Affine reference -> projector map of a projector (u, v, normalized depth) as three rows: x = dot((P, 1), Row). */
	struct FProjectorRows
	{
		FVector4f U;
		FVector4f V;
		FVector4f Depth;
		FVector3f Normal;

		FVector3f Project(const FVector3f& InPosition) const
		{
			return FVector3f(
				U.X * InPosition.X + U.Y * InPosition.Y + U.Z * InPosition.Z + U.W,
				V.X * InPosition.X + V.Y * InPosition.Y + V.Z * InPosition.Z + V.W,
				Depth.X * InPosition.X + Depth.Y * InPosition.Y + Depth.Z * InPosition.Z + Depth.W);
		}
	};

	/** project_steps frame: u = 0.5 + d.Right / W, v = 0.5 - d.Up / H, depth = d.Normal / D with d = P - Center. */
	FProjectorRows MakeProjectorRows(const FCharacterTattooBuilderStampProjector& InProjector);

	/**
	 * Skin mask of a surface data asset (prototype skin_baker final mask): the UV0 corners of every skin triangle, cached per asset and
	 * TopologyRevision. Null when the asset has no geometry.
	 */
	TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> FindOrCreateSkinMask(const UCharacterTattooBuilderSurfaceData* InSurfaceData, int32 InGutterPixels = -1);

	/** Gutter of a skin mask in a request (FCharacterTattooBuilderSkinMaskGeometry::GutterPixels rule). */
	int32 GetSkinMaskGutter(const FCharacterTattooBuilderSurfaceRequest& InSurface);

	/** Order of the contributions of a surface request: UV layers and stamps by StackIndex (INDEX_NONE = array order), stable. */
	struct FContribution
	{
		bool bStamp = false;
		int32 Index = 0;
	};
	void SortContributions(const FCharacterTattooBuilderSurfaceRequest& InSurface, TArray<FContribution>& OutContributions);

	/** True when the stamp contributes in "GPU" (projector) mode, false for "CPU" (patch) mode. */
	inline bool IsProjectorMode(const FCharacterTattooBuilderCompositeStamp& InStamp)
	{
		return InStamp.Projector.IsSet() && InStamp.SurfaceGeometry.IsValid() && InStamp.ConnectedTriangles.IsValid();
	}
}
