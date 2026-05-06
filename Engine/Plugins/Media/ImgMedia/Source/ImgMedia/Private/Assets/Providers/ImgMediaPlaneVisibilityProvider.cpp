// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/Providers/ImgMediaPlaneVisibilityProvider.h"

#include "Assets/MediaSequenceInfo.h"
#include "Assets/Providers/ImgMediaProviderUtils.h"
#include "Async/Async.h"
#include "Components/MeshComponent.h"
#include "ConvexVolume.h"
#include "Engine/Engine.h"
#include "ImgMediaPrivate.h"
#include "ImgMediaSceneViewExtension.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/GarbageCollection.h"

#if WITH_EDITOR
#include "DrawDebugHelpers.h"
#include "Editor.h"
#endif

namespace ImgMediaPlaneProvider
{
	// Plane-specific corner mip cache helpers. The shared CVar accessors and
	// CalculateMipLevelAniso live in ImgMediaProviderUtils.h.
	FORCEINLINE bool GetCachedMipLevel(const TArray<float>& Cache, int32 Address0X, int32 Address0Y, int32 RowSize, float& OutCalculatedLevel)
	{
		const int32 Index = Address0Y * RowSize + Address0X;
		if (Cache[Index] >= 0.0f)
		{
			OutCalculatedLevel = Cache[Index];
			return true;
		}
		return false;
	}

	FORCEINLINE void SetCachedMipLevel(TArray<float>& Cache, int32 Address0X, int32 Address0Y, int32 RowSize, float InCalculatedLevel)
	{
		Cache[Address0Y * RowSize + Address0X] = InCalculatedLevel;
	}

	FORCEINLINE void ResetMipLevelCache(TArray<float>& Cache)
	{
		for (float& Level : Cache)
		{
			Level = -1.0f;
		}
	}
} // namespace ImgMediaPlaneProvider

FImgMediaPlaneVisibilityProvider::FImgMediaPlaneVisibilityProvider(
	const FImgMediaPlaneVisibilityProviderParams& InParams)
	: Params(InParams)
	, PlaneSize(FVector::ZeroVector)
{
	if (UMeshComponent* Mesh = Params.MeshComponent.Get())
	{
		PlaneSize = 2.0f * Mesh->CalcLocalBounds().BoxExtent;
	}
	else
	{
		UE_LOGF(LogImgMedia, Error,
			"FImgMediaPlaneVisibilityProvider is missing its plane mesh component.");
	}
}

bool FImgMediaPlaneVisibilityProvider::IsAlive() const
{
	return Params.MeshComponent.IsValid();
}

void FImgMediaPlaneVisibilityProvider::GatherVisibleTiles(
	const FMediaSequenceInfo& InSequenceInfo,
	FMediaTileVisibilityRequest& OutRequest) const
{
	using namespace ImgMediaPlaneProvider;
	using namespace UE::ImgMediaProviders;

	// Pin the mesh under FGCScopeGuard so GC can't reclaim it between the IsValid/ShouldRender
	// check and the property reads. We snapshot every UObject-derived value we need, then drop
	// the guard for the rest of GatherVisibleTiles - the math below works on plain values, no
	// further UObject access. Holding the guard for milliseconds of frustum walking would
	// stall GC unnecessarily.
	FTransform MeshTransform;
	FVector MeshScale;
	FPrimitiveComponentId MeshPrimitiveSceneId;
	{
		FGCScopeGuard GCGuard;
		UMeshComponent* Mesh = Params.MeshComponent.Get();
		if (Mesh == nullptr || !Mesh->ShouldRender())
		{
			return;
		}
		MeshTransform = Mesh->GetComponentTransform();
		MeshScale = Mesh->GetComponentScale();
		MeshPrimitiveSceneId = Mesh->GetPrimitiveSceneId();
	}

	TSharedPtr<FImgMediaSceneViewExtension, ESPMode::ThreadSafe> SVE = Params.SceneViewExtension.Pin();
	if (!SVE.IsValid())
	{
		return;
	}

	// Select the appropriate set(s) of cached view infos based on the target resolution mask.
	TArray<FImgMediaViewInfo> ViewInfos = SVE->GetViewInfos(Params.TargetViewResolutionMask);

	if (ViewInfos.IsEmpty())
	{
		return;
	}

	// Texel-offset and per-tile mip math divides by the sequence pixel dimensions.
	if (InSequenceInfo.Dim.X <= 0 || InSequenceInfo.Dim.Y <= 0)
	{
		return;
	}

	// Plane provider always advertises its configured upscale level; resolver merges across providers.
	if (Params.MipLevelToUpscale >= 0)
	{
		OutRequest.MipLevelToUpscale = Params.MipLevelToUpscale;
	}

	const float MipMapBias = Params.MipMapLODBias;
	const float MipMapLevelPadding = GetMipLevelPadding();
#if WITH_EDITOR
	const bool bDrawDebugSpheres = GetDebugDrawEnabled();
#endif
	const FIntPoint& SequenceTileNum = InSequenceInfo.TilingDescription.TileNum;

	// Stack-local: GatherVisibleTiles runs outside the resolver mutex, so
	// concurrent calls cannot share state. Reset per view inside the loop below.
	TArray<float> CornerMipLevelsCached;
	CornerMipLevelsCached.SetNum((SequenceTileNum.X + 1) * (SequenceTileNum.Y + 1));

	FVector PlaneCornerWS = MeshTransform.TransformPosition(FVector(0, -0.5f * PlaneSize.Y, 0.5f * PlaneSize.Z));
	FVector DirXWS = MeshTransform.TransformVector(FVector(0, PlaneSize.Y, 0));
	FVector DirYWS = MeshTransform.TransformVector(FVector(0, 0, -PlaneSize.Z));
	FVector TexelOffsetXWS = MeshTransform.TransformVector(FVector(0, PlaneSize.Y / InSequenceInfo.Dim.X, 0));
	FVector TexelOffsetYWS = MeshTransform.TransformVector(FVector(0, 0, -PlaneSize.Z / InSequenceInfo.Dim.Y));

	for (const FImgMediaViewInfo& ViewInfo : ViewInfos)
	{
		if (IsPrimitiveComponentHidden(MeshPrimitiveSceneId, ViewInfo))
		{
			continue;
		}

		ResetMipLevelCache(CornerMipLevelsCached);

		// Get frustum.
		FConvexVolume ViewFrustum;
		GetViewFrustumBounds(ViewFrustum, ViewInfo.OverscanViewProjectionMatrix, false, false);

		const int32 MaxLevel = InSequenceInfo.NumMipLevels - 1;
		int MipLevelDiv = 1 << MaxLevel;

		FIntPoint CurrentNumTiles = FIntPoint(1, 1);

		if (InSequenceInfo.IsTiled())
		{
			CurrentNumTiles.X = FMath::CeilToInt(float(InSequenceInfo.Dim.X) / MipLevelDiv / InSequenceInfo.TilingDescription.TileSize.X);
			CurrentNumTiles.Y = FMath::CeilToInt(float(InSequenceInfo.Dim.Y) / MipLevelDiv / InSequenceInfo.TilingDescription.TileSize.Y);
		}

		// Starting with tiles at the highest mip level
		// Quadtree traversal stack. The output set (OutRequest.VisibleTiles) is order-independent
		// so DFS (Pop from the back) is equivalent to BFS while avoiding TQueue's per-node alloc.
		TArray<FIntVector> Tiles;
		Tiles.Reserve(CurrentNumTiles.X * CurrentNumTiles.Y);
		for (int32 TileY = 0; TileY < CurrentNumTiles.Y; ++TileY)
		{
			for (int32 TileX = 0; TileX < CurrentNumTiles.X; ++TileX)
			{
				Tiles.Emplace(TileX, TileY, MaxLevel);
			}
		}

		while (!Tiles.IsEmpty())
		{
			FIntVector Tile = Tiles.Pop(EAllowShrinking::No);

			int32 CurrentMipLevel = Tile.Z;
			MipLevelDiv = 1 << CurrentMipLevel;

			if (InSequenceInfo.IsTiled())
			{
				CurrentNumTiles.X = FMath::Max(1, FMath::CeilToInt((float(InSequenceInfo.Dim.X) / MipLevelDiv) / InSequenceInfo.TilingDescription.TileSize.X));
				CurrentNumTiles.Y = FMath::Max(1, FMath::CeilToInt((float(InSequenceInfo.Dim.Y) / MipLevelDiv) / InSequenceInfo.TilingDescription.TileSize.Y));
			}

			FVector2f CurrentPartialTileNum = InSequenceInfo.GetPartialTileNum(CurrentMipLevel);

			// Exclude subdivided tiles (enqueued below) that are not present (i.e. mipped sequences with odd number of tiles)
			if (Tile.X >= CurrentNumTiles.X || Tile.Y >= CurrentNumTiles.Y)
			{
				continue;
			}

			// Calculate the tile location in world-space
			float StepX = float(Tile.X + 0.5f) / CurrentPartialTileNum.X;
			float StepY = float(Tile.Y + 0.5f) / CurrentPartialTileNum.Y;
			FVector TileCenterWS = PlaneCornerWS + (DirXWS * StepX + DirYWS * StepY);

			// Calculate the tile radius in world space
			FVector TileSizeWS = (PlaneSize * MeshScale) / FVector(1, CurrentPartialTileNum.X, CurrentPartialTileNum.Y);
			float TileRadiusInWS = 0.5f * (float)FMath::Sqrt(2 * FMath::Square(TileSizeWS.GetAbsMax()));

			// Now we check if tile spherical bounds are in view.
			if (ViewFrustum.IntersectSphere(TileCenterWS, TileRadiusInWS))
			{
				// Calculate the visible mip level range over all tile corners.
				int32 NumVisibleCorners = 0;
				FIntVector2 MipLevelRange = FIntVector2(TNumericLimits<int32>::Max(), 0);
				for (int32 CornerY = 0; CornerY < 2; ++CornerY)
				{
					for (int32 CornerX = 0; CornerX < 2; ++CornerX)
					{
						float CalculatedLevel;
						int32 TileCornerX = Tile.X + CornerX;
						int32 TileCornerY = Tile.Y + CornerY;

						// First we query the cached corner mip levels.
						int32 MaxCornerX = SequenceTileNum.X + 1;
						int32 MaxCornerY = SequenceTileNum.Y + 1;
						FIntPoint BaseLevelCorner;
						BaseLevelCorner.X = FMath::Clamp(TileCornerX << CurrentMipLevel, 0, SequenceTileNum.X);
						BaseLevelCorner.Y = FMath::Clamp(TileCornerY << CurrentMipLevel, 0, SequenceTileNum.Y);
						bool bValidLevel = GetCachedMipLevel(CornerMipLevelsCached, BaseLevelCorner.X, BaseLevelCorner.Y, MaxCornerX, CalculatedLevel);

						// If not found, calculate and cache it.
						if (!bValidLevel)
						{
							float CornerStepX = TileCornerX / CurrentPartialTileNum.X;
							float CornerStepY = TileCornerY / CurrentPartialTileNum.Y;
							FVector CornersWS = PlaneCornerWS + (DirXWS * CornerStepX + DirYWS * CornerStepY);

							if (CalculateMipLevelAniso(ViewInfo, CornersWS, CornersWS + TexelOffsetXWS, CornersWS + TexelOffsetYWS, CalculatedLevel))
							{
								CalculatedLevel += MipMapBias + ViewInfo.MaterialTextureMipBias;

								SetCachedMipLevel(CornerMipLevelsCached, BaseLevelCorner.X, BaseLevelCorner.Y, MaxCornerX, CalculatedLevel);
								bValidLevel = true;
							}
						}

						if (bValidLevel)
						{
							MipLevelRange[0] = FMath::Min(MipLevelRange[0], FMath::Clamp(FMath::FloorToInt32(CalculatedLevel - MipMapLevelPadding), 0, MaxLevel));
							MipLevelRange[1] = FMath::Max(MipLevelRange[1], FMath::Clamp(FMath::CeilToInt32(CalculatedLevel + MipMapLevelPadding), 0, MaxLevel));
							NumVisibleCorners++;
						}
					}
				}

				// As an approximation, we force the lowest mip to 0 if only some corners are behind camera.
				if (NumVisibleCorners > 0 && NumVisibleCorners < 4)
				{
					MipLevelRange[0] = 0;
				}

				// If the lowest (calculated) mip level is below our current mip level, enqueue all 4 sub-tiles for further processing.
				if (MipLevelRange[0] < CurrentMipLevel)
				{
					for (int32 SubY = 0; SubY < FMath::Min(SequenceTileNum.Y, 2); ++SubY)
					{
						for (int32 SubX = 0; SubX < FMath::Min(SequenceTileNum.X, 2); ++SubX)
						{
							Tiles.Emplace((Tile.X << 1) + SubX, (Tile.Y << 1) + SubY, CurrentMipLevel - 1);
						}
					}
				}

				// If the highest (calculated) mip level equals or exceeds our current mip level, we register the tile as visible.
				if (MipLevelRange[1] >= CurrentMipLevel)
				{
					if (!OutRequest.VisibleTiles.Contains(CurrentMipLevel))
					{
						OutRequest.VisibleTiles.Emplace(CurrentMipLevel, FMediaTileSelection(CurrentNumTiles.X, CurrentNumTiles.Y));
					}

					OutRequest.VisibleTiles[CurrentMipLevel].SetVisible(Tile.X, Tile.Y);
				}
#if WITH_EDITOR
				if (bDrawDebugSpheres)
				{
					Async(EAsyncExecution::TaskGraphMainThread, [TileCenterWS, TileRadiusInWS]()
					{
						if (const UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : GWorld)
						{
							DrawDebugSphere(World, TileCenterWS, TileRadiusInWS, 8, FColor::Red, false, 0.05f);
						}
					});
				}
#endif // WITH_EDITOR
			}
		}
	}
}
