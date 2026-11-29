// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "ImageCore.h"
#include "Logging/LogMacros.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "ScopedTransaction.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/ObjectKey.h"

class IMeshPaintComponentAdapter;
class UMeshComponent;
class UTexture;

MESHPAINTINGCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogMeshPaintCore, Log, All);

namespace UE::MeshPaintingCore::Private
{
	/** An undo transaction that can be discarded without discarding a transaction it is nested in. */
	class FNestableTransaction
	{
	public:
		explicit FNestableTransaction(FText const& InDescription);

		/**
		 * Discards the transaction if it is the outermost one. The editor can only cancel a nested transaction by cancelling
		 * the whole outer one, so a nested transaction is left open and the caller must not have changed anything.
		 */
		void Cancel();

	private:
		bool bOutermost = false;
		FScopedTransaction Transaction;
	};

	/** Builds paint adapters on demand. An adapter copies the mesh and builds a BVH, so it is created once per component and LOD. */
	class FAdapterCache
	{
	public:
		/** Returns null if the component has no valid paint geometry for the LOD. */
		MESHPAINTINGCORE_API TSharedPtr<IMeshPaintComponentAdapter> FindOrCreate(UMeshComponent* InComponent, const int32 InLODIndex);

		/** Forgets every adapter. Adapters that are still in use stay alive until their users let go. */
		MESHPAINTINGCORE_API void Reset();

	private:
		TMap<TPair<TObjectKey<UMeshComponent>, int32>, TSharedPtr<IMeshPaintComponentAdapter>> Adapters;
	};

	MESHPAINTINGCORE_API bool IsMirrored(FMatrix const& InComponentToWorld);

	/** Front face normal (not normalized) of a world space triangle. */
	MESHPAINTINGCORE_API FVector GetFrontFaceNormal(FVector const& InV0, FVector const& InV1, FVector const& InV2, const bool bInMirrored);

	bool DoesComponentOverlapSphere(UMeshComponent const* InComponent, FVector const& InCenter, const double InRadius);

	/** Returns the triangles of the adapter that may overlap a world space sphere. */
	TArray<uint32> FindTrianglesInSphere(IMeshPaintComponentAdapter const& InAdapter, FMatrix const& InComponentToWorld, FVector const& InCenter, const double InRadius);

	/** Vertex colors are indexed by render vertex, so the adapter geometry must be that render LOD and not a substitute such as a Nanite fallback override. */
	bool HasMatchingVertexLayout(UMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter, const int32 InLODIndex);

	/** Returns source mip 0 as linear RGBA32F. Fails for textures with several blocks, layers or slices. */
	MESHPAINTINGCORE_API bool DecodeTextureSource(UTexture* InTexture, FImage& OutImage, ERawImageFormat::Type& OutSourceFormat, EGammaSpace& OutSourceGammaSpace);

	/** Geometry of one target, for closest point queries. */
	struct FSurface
	{
		UMeshComponent const* Component = nullptr;
		IMeshPaintComponentAdapter const* Adapter = nullptr;
	};

	struct FClosestSurfacePoint
	{
		/** Index into the surfaces searched, INDEX_NONE when nothing is within the search distance. */
		int32 SurfaceIndex = INDEX_NONE;
		/** The closest triangle, among the triangles of the surface's adapter. */
		int32 TriangleIndex = INDEX_NONE;
		/** Vertices of the closest triangle. */
		int32 VertexIndices[3] = { 0, 0, 0 };
		/** Weights of those vertices at the closest point. */
		FVector Barycentrics = FVector::ZeroVector;
		/** World space closest point. */
		FVector Location = FVector::ZeroVector;

		bool IsValid() const
		{
			return SurfaceIndex != INDEX_NONE;
		}
	};

	/** Finds the point on the surfaces closest to a world location, searching up to InMaxDistance. The first surface wins ties. */
	MESHPAINTINGCORE_API FClosestSurfacePoint FindClosestSurfacePoint(TConstArrayView<FSurface> InSurfaces, FVector const& InLocation, const double InMaxDistance);
}
