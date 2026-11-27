// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintTextureCpuBackend.h"

#include "Components/MeshComponent.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSession.h"

namespace UE::MeshPaintingCore::Private
{
	FTextureCpuBackend::FTextureCpuBackend(FMeshPaintSession* InSession)
		: AdapterCache((InSession != nullptr) ? InSession->GetAdapterCache() : OwnAdapterCache)
	{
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

		UTexture* Texture = Component->GetMeshPaintTexture();
		if (Texture == nullptr)
		{
			return false;
		}

		// Texture color painting always uses LOD 0 geometry.
		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, 0);
		if (!Adapter.IsValid() || !Adapter->SupportsTextureColorPaint())
		{
			return false;
		}

		const int32 UVChannel = Component->GetMeshPaintTextureCoordinateIndex();
		if (UVChannel < 0 || UVChannel >= Adapter->GetNumUVChannels())
		{
			return false;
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
		return true;
	}

	/**
	 * Gathers the coverage of a dab on the texels of a triangle. With a zero gutter, only texel centers inside the triangle
	 * count. With a gutter, it is the texel centers outside the triangle but within that many texels of it, so bilinear
	 * filtering and mips don't pull unpainted texels in along UV seams.
	 * A texel reached through several triangles or targets keeps the largest coverage.
	 */
	bool FTextureCpuBackend::RasterizeTriangle(FRasterTriangle const& InTriangle, const double InGutter, FBrushFrame const& InFrame, FWorkingTexture& InOutTexture) const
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
				const float Amount = ComputePaintAmount(InFrame, WorldPosition);
				if (Amount <= 0.0f)
				{
					continue;
				}

				float& TexelCoverage = Coverage.FindOrAdd(TexelIndex, 0.0f);
				TexelCoverage = FMath::Max(TexelCoverage, Amount);
				bPainted = true;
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
		TArray<FVector> const& Vertices = Adapter.GetMeshVertices();
		TArray<uint32> const& Indices = Adapter.GetMeshIndices();

		TArray<FRasterTriangle> RasterTriangles;
		for (const uint32 TriangleIndex : FindTrianglesInSphere(Adapter, ComponentToWorld, InFrame.Location, GetBrushBoundsRadius(InFrame)))
		{
			FRasterTriangle RasterTriangle;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexIndex = (int32)Indices[TriangleIndex * 3 + Corner];
				FVector2D UV;
				Adapter.GetTextureCoordinate(VertexIndex, InOutTarget.UVChannel, UV);
				RasterTriangle.Texel[Corner] = UV * TextureSize;
				RasterTriangle.World[Corner] = ComponentToWorld.TransformPosition(Vertices[VertexIndex]);
			}

			if (InBrush.bOnlyFrontFacing)
			{
				const FVector FrontFaceNormal = GetFrontFaceNormal(RasterTriangle.World[0], RasterTriangle.World[1], RasterTriangle.World[2], bMirrored);
				if (FVector::DotProduct(FrontFaceNormal, InFrame.Normal) <= 0.0)
				{
					continue;
				}
			}
			RasterTriangles.Add(RasterTriangle);
		}

		constexpr double GutterTexels = 1.0;
		bool bPainted = false;
		for (FRasterTriangle const& RasterTriangle : RasterTriangles)
		{
			bPainted |= RasterizeTriangle(RasterTriangle, 0.0, InFrame, WorkingTexture);
			bPainted |= RasterizeTriangle(RasterTriangle, GutterTexels, InFrame, WorkingTexture);
		}

		InOutTarget.bPainted |= bPainted;
	}

	void FTextureCpuBackend::ApplyDabCoverage(FWorkingTexture& InOutTexture, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush)
	{
		// A gutter never overrides a texel that a triangle covers.
		for (TPair<int32, float> const& Gutter : InOutTexture.DabGutterCoverage)
		{
			if (!InOutTexture.DabCoverage.Contains(Gutter.Key))
			{
				InOutTexture.DabCoverage.Add(Gutter.Key, Gutter.Value);
			}
		}

		TArrayView64<FLinearColor> Pixels = InOutTexture.Image.AsRGBA32F();
		for (TPair<int32, float> const& Texel : InOutTexture.DabCoverage)
		{
			FStrokeTexel* StrokeTexel = InOutTexture.StrokeTexels.Find(Texel.Key);
			if (StrokeTexel == nullptr)
			{
				StrokeTexel = &InOutTexture.StrokeTexels.Add(Texel.Key);
				StrokeTexel->Start = Pixels[Texel.Key];
			}

			AccumulateStrokeLayer(InFrame.Color, Texel.Value, StrokeTexel->Layer);
			Pixels[Texel.Key] = ComposeStrokeResult(InBrush, StrokeTexel->Start, StrokeTexel->Layer);
			InOutTexture.bModified = true;
		}

		InOutTexture.DabCoverage.Reset();
		InOutTexture.DabGutterCoverage.Reset();
	}

	void FTextureCpuBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		for (FMeshPaintDab const& Dab : InDabs)
		{
			const FBrushFrame Frame = MakeBrushFrame(InBrush, Dab);
			const double BoundsRadius = GetBrushBoundsRadius(Frame);

			// Every target first, so a texel that several of them reach takes the dab once, with its largest coverage.
			for (FTarget& Target : Targets)
			{
				UMeshComponent const* Component = Target.Key.Component.Get();
				if (Component == nullptr || !DoesComponentOverlapSphere(Component, Frame.Location, BoundsRadius))
				{
					continue;
				}

				GatherDabCoverage(Target, Frame, InBrush);
			}

			for (FWorkingTexture& WorkingTexture : Textures)
			{
				ApplyDabCoverage(WorkingTexture, Frame, InBrush);
			}
		}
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
			Texture->Source.Init(FImageView(EncodedImage));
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
			const int32 X = FMath::Clamp(FMath::FloorToInt32(UV.X * Width), 0, Width - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(UV.Y * Height), 0, Height - 1);

			FMeshPaintSample& Result = Samples[LocationIndex];
			Result.bValid = true;
			Result.Color = Image.AsRGBA32F()[(int64)Y * Width + X];
			Result.Location = Closest.Location;
		}
		return Samples;
	}
}
