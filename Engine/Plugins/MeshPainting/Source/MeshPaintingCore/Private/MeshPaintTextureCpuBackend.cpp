// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTextureCpuBackend.h"

#include "Components/MeshComponent.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSession.h"
#include "MeshPaintUVWrap.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintingCore::Private
{
	FTextureCpuBackend::FTextureCpuBackend(FMeshPaintSession* InSession)
		: AdapterCache((InSession != nullptr) ? InSession->GetAdapterCache() : OwnAdapterCache)
		, Session(InSession)
	{
	}

	FTextureCpuBackend::FTextureCpuBackend(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams)
		: FTextureCpuBackend(InParams.Session)
	{
		bTextureAsset = InTarget == EMeshPaintStrokeTarget::TextureAsset;
		TargetTexture = InParams.Texture;
		TargetUVChannel = InParams.UVChannel;
	}

	bool FTextureCpuBackend::BeginTarget(FMeshPaintTargetKey const& InKey)
	{
		UMeshComponent* Component = InKey.Component.Get();
		if (Component == nullptr)
		{
			return false;
		}
		if (Targets.ContainsByPredicate([&InKey](FTarget const& InTarget) { return InTarget.Key == InKey; }))
		{
			return true;
		}

		UTexture* Texture = nullptr;
		int32 UVChannel = 0;
		if (bTextureAsset)
		{
			UTexture2D* AssetTexture = TargetTexture.Get();
			if (AssetTexture == nullptr)
			{
				return false;
			}
			const ETextureAssetPaintSupport Support = GetTextureAssetPaintSupport(AssetTexture);
			if (Support != ETextureAssetPaintSupport::Paintable)
			{
				if (!bWarnedUnpaintableTexture)
				{
					bWarnedUnpaintableTexture = true;
					UE_LOGF(LogMeshPaintCore, Warning, "Can't paint %ls: %ls", *AssetTexture->GetPathName(), *GetTextureAssetPaintSupportText(Support).ToString());
				}
				return false;
			}
			Texture = AssetTexture;
			UVChannel = TargetUVChannel;
		}
		else
		{
			Texture = Component->GetMeshPaintTexture();
			if (Texture == nullptr)
			{
				return false;
			}
			UVChannel = Component->GetMeshPaintTextureCoordinateIndex();
		}

		// Texture painting always uses LOD 0 geometry.
		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, 0);
		if (!Adapter.IsValid())
		{
			UE_LOGF(LogMeshPaintCore, Display, "Can't paint %ls: there is no paint adapter for its mesh.", *Component->GetPathName());
			return false;
		}
		const bool bSupportsPaint = bTextureAsset ? Adapter->SupportsTexturePaint() : Adapter->SupportsTextureColorPaint();
		if (!bSupportsPaint)
		{
			UE_LOGF(LogMeshPaintCore, Display, "Can't paint %ls: its paint adapter doesn't support this kind of texture painting.", *Component->GetPathName());
			return false;
		}

		if (UVChannel < 0 || UVChannel >= Adapter->GetNumUVChannels())
		{
			UE_LOGF(LogMeshPaintCore, Display, "Can't paint %ls: UV channel %d is not one of the %d channels of its mesh.", *Component->GetPathName(), UVChannel, Adapter->GetNumUVChannels());
			return false;
		}

		FMeshPaintTextureSections Sections;
		if (bTextureAsset)
		{
			Sections = FindSectionsSamplingTexture(Component, Texture, Adapter.Get());
			if (Sections.SectionIndices.IsEmpty())
			{
				// Expected for a selected component that doesn't use the texture, so not a warning.
				UE_LOGF(LogMeshPaintCore, Log, "%ls is not painted in this stroke: none of its materials samples %ls.", *Component->GetPathName(), *Texture->GetPathName());
				return false;
			}
		}
		else
		{
			Sections.bAllSections = true;
		}

		int32 TextureIndex = Textures.IndexOfByPredicate([Texture](FWorkingTexture const& InWorkingTexture)
		{
			return InWorkingTexture.Texture.Get() == Texture;
		});
		if (TextureIndex == INDEX_NONE)
		{
			FWorkingTexture NewTexture;
			if (!DecodeTextureSource(Texture, NewTexture.Image, NewTexture.SourceFormat, NewTexture.SourceGammaSpace))
			{
				UE_LOGF(LogMeshPaintCore, Warning, "Can't paint %ls, its source data can't be decoded.", *Texture->GetPathName());
				return false;
			}
			NewTexture.Texture = Texture;
			TextureIndex = Textures.Add(MoveTemp(NewTexture));
		}

		FTarget& NewTarget = Targets.AddDefaulted_GetRef();
		NewTarget.Key = InKey;
		NewTarget.Adapter = MoveTemp(Adapter);
		NewTarget.TextureIndex = TextureIndex;
		NewTarget.UVChannel = UVChannel;
		NewTarget.Sections = MoveTemp(Sections);
		return true;
	}

	/**
	 * Gathers the coverage of a dab on the texels of a triangle. With a zero gutter, only texel centers inside the triangle
	 * count. With a gutter, it is the texel centers outside the triangle but within that many texels of it, so bilinear
	 * filtering and mips don't pull unpainted texels in along UV seams.
	 * A texel reached through several triangles or targets keeps the largest coverage.
	 */
	bool FTextureCpuBackend::RasterizeTriangle(FRasterTriangle const& InTriangle, const double InGutter, FGetTexelCoverage InGetCoverage, FSphere const* InKeepUncoveredWithin, FWorkingTexture& InOutTexture) const
	{
		const int32 Width = (int32)InOutTexture.Image.SizeX;
		const int32 Height = (int32)InOutTexture.Image.SizeY;
		TMap<int32, float>& Coverage = (InGutter > 0.0) ? InOutTexture.DabGutterCoverage : InOutTexture.DabCoverage;

		FVector2D const& P0 = InTriangle.Texel[0];
		FVector2D const& P1 = InTriangle.Texel[1];
		FVector2D const& P2 = InTriangle.Texel[2];
		const FVector2D Edge1 = P1 - P0;
		const FVector2D Edge2 = P2 - P0;
		const double Area = FVector2D::CrossProduct(Edge1, Edge2);
		if (FMath::Abs(Area) < UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}
		const double InvArea = 1.0 / Area;

		const FVector2D BoundsMin = FVector2D::Min(P0, FVector2D::Min(P1, P2));
		const FVector2D BoundsMax = FVector2D::Max(P0, FVector2D::Max(P1, P2));
		// A triangle that lies wholly outside the texture must not spill its gutter onto the texels along the border.
		// The GPU atlas leaves the same triangles out.
		if (BoundsMin.X >= (double)Width || BoundsMin.Y >= (double)Height || BoundsMax.X <= 0.0 || BoundsMax.Y <= 0.0)
		{
			return false;
		}
		const int32 MinX = FMath::Max(0, FMath::FloorToInt32(BoundsMin.X - InGutter - 0.5));
		const int32 MinY = FMath::Max(0, FMath::FloorToInt32(BoundsMin.Y - InGutter - 0.5));
		const int32 MaxX = FMath::Min(Width - 1, FMath::CeilToInt32(BoundsMax.X + InGutter - 0.5));
		const int32 MaxY = FMath::Min(Height - 1, FMath::CeilToInt32(BoundsMax.Y + InGutter - 0.5));

		bool bPainted = false;
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				const int32 TexelIndex = Y * Width + X;

				FVector2D Point(X + 0.5, Y + 0.5);
				double Barycentric1 = FVector2D::CrossProduct(Point - P0, Edge2) * InvArea;
				double Barycentric2 = FVector2D::CrossProduct(Edge1, Point - P0) * InvArea;
				const bool bInside = Barycentric1 >= 0.0 && Barycentric2 >= 0.0 && (Barycentric1 + Barycentric2) <= 1.0;

				if (bInside != (InGutter <= 0.0))
				{
					// Texels inside the triangle belong to the pass without a gutter, the others to the gutter pass.
					continue;
				}
				if (!bInside)
				{
					const FVector2D Closest01 = FMath::ClosestPointOnSegment2D(Point, P0, P1);
					const FVector2D Closest12 = FMath::ClosestPointOnSegment2D(Point, P1, P2);
					const FVector2D Closest20 = FMath::ClosestPointOnSegment2D(Point, P2, P0);
					const double Distance01 = FVector2D::DistSquared(Point, Closest01);
					const double Distance12 = FVector2D::DistSquared(Point, Closest12);
					const double Distance20 = FVector2D::DistSquared(Point, Closest20);
					const double ClosestDistance = FMath::Min3(Distance01, Distance12, Distance20);
					if (ClosestDistance > FMath::Square(InGutter))
					{
						continue;
					}

					Point = (ClosestDistance == Distance01) ? Closest01 : ((ClosestDistance == Distance12) ? Closest12 : Closest20);
					Barycentric1 = FMath::Clamp(FVector2D::CrossProduct(Point - P0, Edge2) * InvArea, 0.0, 1.0);
					Barycentric2 = FMath::Clamp(FVector2D::CrossProduct(Edge1, Point - P0) * InvArea, 0.0, 1.0 - Barycentric1);
				}

				const double Barycentric0 = 1.0 - Barycentric1 - Barycentric2;
				const FVector WorldPosition = InTriangle.World[0] * Barycentric0 + InTriangle.World[1] * Barycentric1 + InTriangle.World[2] * Barycentric2;
				const float Amount = InGetCoverage(WorldPosition);
				if (Amount <= 0.0f)
				{
					// The round brush fades out continuously, so a gutter value from a neighbouring triangle is close to what
					// the texel would get. The edge of an alpha is a step, so a texel inside a triangle keeps its own 0.
					if (InKeepUncoveredWithin != nullptr && bInside && FVector::DistSquared(WorldPosition, InKeepUncoveredWithin->Center) <= FMath::Square(InKeepUncoveredWithin->W))
					{
						Coverage.FindOrAdd(TexelIndex, 0.0f);
					}
					continue;
				}

				float& TexelCoverage = Coverage.FindOrAdd(TexelIndex, 0.0f);
				TexelCoverage = FMath::Max(TexelCoverage, Amount);
				bPainted = true;
			}
		}
		return bPainted;
	}

	FTextureCpuBackend::FRasterTriangle FTextureCpuBackend::MakeRasterTriangle(FTarget const& InTarget, FMatrix const& InComponentToWorld, const FVector2D InTextureSize, const uint32 InTriangleIndex) const
	{
		IMeshPaintComponentAdapter const& Adapter = *InTarget.Adapter;
		TArray<FVector> const& Vertices = Adapter.GetMeshVertices();
		TArray<uint32> const& Indices = Adapter.GetMeshIndices();

		FRasterTriangle RasterTriangle;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 VertexIndex = (int32)Indices[InTriangleIndex * 3 + Corner];
			FVector2D UV;
			Adapter.GetTextureCoordinate(VertexIndex, InTarget.UVChannel, UV);
			RasterTriangle.Texel[Corner] = UV * InTextureSize;
			RasterTriangle.World[Corner] = InComponentToWorld.TransformPosition(Vertices[VertexIndex]);
		}
		return RasterTriangle;
	}

	bool FTextureCpuBackend::RasterizeTriangleWithGutter(FRasterTriangle const& InTriangle, FGetTexelCoverage InGetCoverage, FSphere const* InKeepUncoveredWithin, FWorkingTexture& InOutTexture) const
	{
		constexpr double GutterTexels = 1.0;

		// The texture repeats: a triangle paints the texels it maps to in every whole UV tile it touches.
		const FVector2D TextureSize((double)InOutTexture.Image.SizeX, (double)InOutTexture.Image.SizeY);
		const FVector2D TexelMin = FVector2D::Min(InTriangle.Texel[0], FVector2D::Min(InTriangle.Texel[1], InTriangle.Texel[2]));
		const FVector2D TexelMax = FVector2D::Max(InTriangle.Texel[0], FVector2D::Max(InTriangle.Texel[1], InTriangle.Texel[2]));
		FIntPoint FirstTile;
		FIntPoint NumTiles;
		if (!GetUVWrapTiles(TexelMin / TextureSize, TexelMax / TextureSize, FirstTile, NumTiles))
		{
			return false;
		}

		bool bPainted = false;
		for (int32 TileY = FirstTile.Y; TileY < FirstTile.Y + NumTiles.Y; ++TileY)
		{
			for (int32 TileX = FirstTile.X; TileX < FirstTile.X + NumTiles.X; ++TileX)
			{
				FRasterTriangle TileTriangle = InTriangle;
				const FVector2D TileOffset = FVector2D((double)TileX, (double)TileY) * TextureSize;
				for (FVector2D& Texel : TileTriangle.Texel)
				{
					Texel -= TileOffset;
				}
				bPainted |= RasterizeTriangle(TileTriangle, 0.0, InGetCoverage, InKeepUncoveredWithin, InOutTexture);
				bPainted |= RasterizeTriangle(TileTriangle, GutterTexels, InGetCoverage, InKeepUncoveredWithin, InOutTexture);
			}
		}
		return bPainted;
	}

	void FTextureCpuBackend::GatherDabCoverage(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush)
	{
		IMeshPaintComponentAdapter const& Adapter = *InOutTarget.Adapter;
		FWorkingTexture& WorkingTexture = Textures[InOutTarget.TextureIndex];
		const FVector2D TextureSize((double)WorkingTexture.Image.SizeX, (double)WorkingTexture.Image.SizeY);

		const FMatrix ComponentToWorld = Adapter.GetComponentToWorldMatrix();
		const bool bMirrored = IsMirrored(ComponentToWorld);

		const float BackfaceCosine = GetBackfaceCosine(InBrush);
		TArray<FRasterTriangle> RasterTriangles;
		for (const uint32 TriangleIndex : FindTrianglesInSphere(Adapter, ComponentToWorld, InFrame.Location, GetBrushBoundsRadius(InFrame.Falloff, InFrame.Alpha.IsValid())))
		{
			if (!InOutTarget.Sections.HasTriangle((int32)TriangleIndex))
			{
				continue;
			}
			const FRasterTriangle RasterTriangle = MakeRasterTriangle(InOutTarget, ComponentToWorld, TextureSize, TriangleIndex);

			if (BackfaceCosine >= -1.0f)
			{
				// The tolerance is tiny, so that only a degenerate triangle has no normal.
				const FVector FrontFaceNormal = GetFrontFaceNormal(RasterTriangle.World[0], RasterTriangle.World[1], RasterTriangle.World[2], bMirrored).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER * UE_DOUBLE_SMALL_NUMBER);
				if (!IsFacingBrush((float)FVector::DotProduct(FrontFaceNormal, InFrame.Normal), BackfaceCosine))
				{
					continue;
				}
			}
			RasterTriangles.Add(RasterTriangle);
		}

		const auto GetDabCoverage = [&InFrame](FVector const& InWorldPosition) -> float
		{
			return ComputePaintAmount(InFrame, InWorldPosition);
		};
		// A gutter texel takes the coverage of the closest point of its triangle, which is at most a texel away, so only the inside
		// texels that close to the brush bounds can be reached by a gutter that paints. Keeping only those bounds the cost to the dab.
		FSphere KeepUncoveredSphere(InFrame.Location, 0.0);
		if (InFrame.Alpha.IsValid())
		{
			if (InOutTarget.LocalTexelWorldSize < 0.0f)
			{
				InOutTarget.LocalTexelWorldSize = ComputeLocalTexelWorldSize(InOutTarget);
			}
			KeepUncoveredSphere.W = GetBrushBoundsRadius(InFrame.Falloff, true) + (double)InOutTarget.LocalTexelWorldSize * GetAverageScale(ComponentToWorld);
		}
		FSphere const* KeepUncoveredWithin = InFrame.Alpha.IsValid() ? &KeepUncoveredSphere : nullptr;

		bool bPainted = false;
		for (FRasterTriangle const& RasterTriangle : RasterTriangles)
		{
			bPainted |= RasterizeTriangleWithGutter(RasterTriangle, GetDabCoverage, KeepUncoveredWithin, WorkingTexture);
		}

		InOutTarget.bPainted |= bPainted;
	}

	void FTextureCpuBackend::ApplyGatheredCoverage(FWorkingTexture& InOutTexture, FLinearColor const& InColor, const float InFlow, FMeshPaintBrush const& InBrush)
	{
		// A gutter never overrides a texel that a triangle covers.
		for (TPair<int32, float> const& Gutter : InOutTexture.DabGutterCoverage)
		{
			if (!InOutTexture.DabCoverage.Contains(Gutter.Key))
			{
				InOutTexture.DabCoverage.Add(Gutter.Key, Gutter.Value);
			}
		}
		LargestDabGatherCount = FMath::Max(LargestDabGatherCount, InOutTexture.DabCoverage.Num());

		TArrayView64<FLinearColor> Pixels = InOutTexture.Image.AsRGBA32F();
		for (TPair<int32, float> const& Texel : InOutTexture.DabCoverage)
		{
			// An inside texel an alpha leaves at 0 is only there to keep the gutter off it.
			if (Texel.Value <= 0.0f)
			{
				continue;
			}
			FStrokeTexel* StrokeTexel = InOutTexture.StrokeTexels.Find(Texel.Key);
			if (StrokeTexel == nullptr)
			{
				StrokeTexel = &InOutTexture.StrokeTexels.Add(Texel.Key);
				StrokeTexel->Start = Pixels[Texel.Key];
			}

			AccumulateStrokeLayer(InColor, Texel.Value, InFlow, StrokeTexel->Layer);
			Pixels[Texel.Key] = ComposeStrokeResult(InBrush, StrokeTexel->Start, StrokeTexel->Layer);
			InOutTexture.bModified = true;
		}

		InOutTexture.DabCoverage.Reset();
		InOutTexture.DabGutterCoverage.Reset();
	}

	void FTextureCpuBackend::SetBrushAlpha(UTexture2D* InTexture, TConstArrayView<FMeshPaintTargetKey> InTargets)
	{
		BrushAlpha = (Session != nullptr) ? Session->FindOrAddBrushAlpha(InTexture) : OwnBrushAlphaCache.FindOrAdd(InTexture);
	}

	float FTextureCpuBackend::ComputeLocalTexelWorldSize(FTarget const& InTarget) const
	{
		IMeshPaintComponentAdapter const& Adapter = *InTarget.Adapter;
		TArray<FVector> const& Vertices = Adapter.GetMeshVertices();
		TArray<uint32> const& Indices = Adapter.GetMeshIndices();

		double SurfaceArea = 0.0;
		double UVArea = 0.0;
		for (int32 FirstIndex = 0; FirstIndex + 2 < Indices.Num(); FirstIndex += 3)
		{
			if (!InTarget.Sections.HasTriangle(FirstIndex / 3))
			{
				continue;
			}
			FVector Positions[3];
			FVector2D UVs[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexIndex = (int32)Indices[FirstIndex + Corner];
				Positions[Corner] = Vertices[VertexIndex];
				Adapter.GetTextureCoordinate(VertexIndex, InTarget.UVChannel, UVs[Corner]);
			}
			SurfaceArea += 0.5 * FVector::CrossProduct(Positions[1] - Positions[0], Positions[2] - Positions[0]).Size();
			UVArea += 0.5 * FMath::Abs(FVector2D::CrossProduct(UVs[1] - UVs[0], UVs[2] - UVs[0]));
		}

		FImage const& Image = Textures[InTarget.TextureIndex].Image;
		return ComputeTexelWorldSize(SurfaceArea, UVArea, FIntPoint((int32)Image.SizeX, (int32)Image.SizeY));
	}

	void FTextureCpuBackend::ComputeAlphaMips(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, TArray<float>& OutMips)
	{
		const FBrushFalloff Falloff = MakeBrushFalloff(InBrush);
		const double BoundsRadius = GetBrushBoundsRadius(Falloff, true);
		TArray<float> LargestTexelWorldSizes;
		LargestTexelWorldSizes.Init(0.0f, Textures.Num());
		for (FTarget& Target : Targets)
		{
			UMeshComponent const* Component = Target.Key.Component.Get();
			if (Component == nullptr)
			{
				continue;
			}
			const bool bReached = InDabs.ContainsByPredicate([Component, BoundsRadius](FMeshPaintDab const& InDab)
			{
				return DoesComponentOverlapSphere(Component, InDab.Location, BoundsRadius);
			});
			if (!bReached)
			{
				continue;
			}

			if (Target.LocalTexelWorldSize < 0.0f)
			{
				Target.LocalTexelWorldSize = ComputeLocalTexelWorldSize(Target);
			}
			const float TexelWorldSize = Target.LocalTexelWorldSize * (float)GetAverageScale(Target.Adapter->GetComponentToWorldMatrix());
			LargestTexelWorldSizes[Target.TextureIndex] = FMath::Max(LargestTexelWorldSizes[Target.TextureIndex], TexelWorldSize);
		}

		const FIntPoint AlphaSize = BrushAlpha->GetMipSize(0);
		OutMips.Reset(Textures.Num());
		for (const float LargestTexelWorldSize : LargestTexelWorldSizes)
		{
			OutMips.Add(ComputeBrushAlphaMip(Falloff.Radius, FMath::Max(AlphaSize.X, AlphaSize.Y), LargestTexelWorldSize));
		}
	}

	void FTextureCpuBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		// A dab without flow changes no texel, and its targets must not count as painted, or the stroke would record an undo entry.
		if (!(InBrush.Flow > 0.0f))
		{
			return;
		}

		// Each working texture takes the mip of its own texels, as each pass of the GPU backend does.
		TArray<float> AlphaMips;
		if (BrushAlpha.IsValid())
		{
			ComputeAlphaMips(InDabs, InBrush, AlphaMips);
		}
		for (FMeshPaintDab const& Dab : InDabs)
		{
			FBrushFrame Frame = MakeBrushFrame(InBrush, Dab);
			Frame.Alpha = BrushAlpha;
			const double BoundsRadius = GetBrushBoundsRadius(Frame.Falloff, Frame.Alpha.IsValid());

			// Every target first, so a texel that several of them reach takes the dab once, with its largest coverage.
			for (FTarget& Target : Targets)
			{
				UMeshComponent const* Component = Target.Key.Component.Get();
				if (Component == nullptr || !DoesComponentOverlapSphere(Component, Frame.Location, BoundsRadius))
				{
					continue;
				}

				if (Frame.Alpha.IsValid())
				{
					Frame.AlphaMip = AlphaMips[Target.TextureIndex];
				}
				GatherDabCoverage(Target, Frame, InBrush);
			}

			for (FWorkingTexture& WorkingTexture : Textures)
			{
				ApplyGatheredCoverage(WorkingTexture, Frame.Color, InBrush.Flow, InBrush);
			}
		}
	}

	bool FTextureCpuBackend::Fill(FMeshPaintBrush const& InBrush)
	{
		// A fill has no dab: no falloff, no facing test and no flow. Every texel a triangle or its gutter covers takes the paint
		// color at the brush strength, as one dab of a stroke at full coverage would.
		const float Coverage = FMath::Clamp(InBrush.Strength, 0.0f, 1.0f);
		if (!(Coverage > 0.0f))
		{
			// The targets must not count as painted, or the stroke would record an undo entry.
			return true;
		}

		const auto GetFillCoverage = [Coverage](FVector const&) -> float
		{
			return Coverage;
		};

		// Every target first, so a texture that several of them share takes the fill once.
		for (FTarget& Target : Targets)
		{
			if (!Target.Key.Component.IsValid())
			{
				continue;
			}

			FWorkingTexture& WorkingTexture = Textures[Target.TextureIndex];
			const FVector2D TextureSize((double)WorkingTexture.Image.SizeX, (double)WorkingTexture.Image.SizeY);
			const FMatrix ComponentToWorld = Target.Adapter->GetComponentToWorldMatrix();
			const int32 NumTriangles = Target.Adapter->GetMeshIndices().Num() / 3;
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				if (!Target.Sections.HasTriangle(TriangleIndex))
				{
					continue;
				}
				const FRasterTriangle RasterTriangle = MakeRasterTriangle(Target, ComponentToWorld, TextureSize, (uint32)TriangleIndex);
				Target.bPainted |= RasterizeTriangleWithGutter(RasterTriangle, GetFillCoverage, nullptr, WorkingTexture);
			}
		}

		for (FWorkingTexture& WorkingTexture : Textures)
		{
			ApplyGatheredCoverage(WorkingTexture, InBrush.PaintColor, 1.0f, InBrush);
		}
		return true;
	}

	void FTextureCpuBackend::UpdatePreview()
	{
		// Showing the working image means rebuilding the texture, which is the cost of a commit. The GPU backend is the interactive one.
	}

	void FTextureCpuBackend::Commit(FMeshPaintCommitCompletion InOnComplete)
	{
		for (FWorkingTexture& WorkingTexture : Textures)
		{
			UTexture* Texture = WorkingTexture.Texture.Get();
			if (!WorkingTexture.bModified || Texture == nullptr)
			{
				continue;
			}

			// Keep the source format, so painting never lowers the precision of a texture.
			FImage EncodedImage;
			WorkingTexture.Image.CopyTo(EncodedImage, WorkingTexture.SourceFormat, WorkingTexture.SourceGammaSpace);

			Texture->SetFlags(RF_Transactional);
			Texture->PreEditChange(nullptr);
			Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(EncodedImage));
			if (UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
			{
				Texture2D->bHasBeenPaintedInEditor = true;
			}
			// Rebuilds mips and the platform data. Mesh paint textures then refresh the scene proxies that use them.
			Texture->PostEditChange();
		}
		Targets.Reset();
		Textures.Reset();

		if (InOnComplete)
		{
			InOnComplete();
		}
	}

	void FTextureCpuBackend::Cancel()
	{
		Targets.Reset();
		Textures.Reset();
	}

	void FTextureCpuBackend::GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const
	{
		for (FTarget const& Target : Targets)
		{
			if (Target.bPainted && Target.Key.Component.IsValid())
			{
				OutKeys.Add(Target.Key);
			}
		}
	}

	TArray<FMeshPaintSample> FTextureCpuBackend::Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const
	{
		TArray<FSurface> Surfaces;
		Surfaces.Reserve(Targets.Num());
		for (FTarget const& Target : Targets)
		{
			Surfaces.Add({ Target.Key.Component.Get(), Target.Adapter.Get() });
		}

		TArray<FMeshPaintSample> Samples;
		Samples.SetNum(InLocations.Num());
		for (int32 LocationIndex = 0; LocationIndex < InLocations.Num(); ++LocationIndex)
		{
			const FClosestSurfacePoint Closest = FindClosestSurfacePoint(Surfaces, InLocations[LocationIndex], FMath::Max(InMaxDistance, 0.0f));
			if (!Closest.IsValid())
			{
				continue;
			}

			FTarget const& Target = Targets[Closest.SurfaceIndex];
			if (!Target.Sections.HasTriangle(Closest.TriangleIndex))
			{
				continue;
			}
			FVector2D UV = FVector2D::ZeroVector;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				FVector2D CornerUV;
				Target.Adapter->GetTextureCoordinate(Closest.VertexIndices[Corner], Target.UVChannel, CornerUV);
				UV += CornerUV * Closest.Barycentrics[Corner];
			}

			FImage const& Image = Textures[Target.TextureIndex].Image;
			const int32 Width = (int32)Image.SizeX;
			const int32 Height = (int32)Image.SizeY;
			// The texture repeats, as it does for the strokes.
			const int32 X = FMath::Clamp(FMath::FloorToInt32(FMath::Frac(UV.X) * Width), 0, Width - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(FMath::Frac(UV.Y) * Height), 0, Height - 1);

			FMeshPaintSample& Result = Samples[LocationIndex];
			Result.bValid = true;
			Result.Color = Image.AsRGBA32F()[(int64)Y * Width + X];
			Result.Location = Closest.Location;
		}
		return Samples;
	}
}
