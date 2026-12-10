// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"

#include "Async/ParallelFor.h"
#include "TattooBuilder/CharacterTattooBuilderPasses.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"
#include "TattooBuilder/CharacterTattooBuilderStampPasses.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderCPU, Log, All);

namespace UE::CharacterEditTools::Tattoo::CPU
{
	namespace Private
	{
		/** Rows per raster band: triangles are binned per band and drawn in order inside it, so overlaps keep primitive order. */
		static constexpr int32 RasterBandRows = 16;
		/** Sub-pixel precision of the GPU rasteriser (8 bits on current hardware). */
		static constexpr double SubPixelSteps = 256.0;

		static double Edge(const FVector2d& A, const FVector2d& B, const FVector2d& P)
		{
			return (B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X);
		}

		/** Top-left rule in a V-down raster for a triangle whose interior has Edge > 0. */
		static bool IsTopLeft(const FVector2d& A, const FVector2d& B)
		{
			const FVector2d D = B - A;
			return D.Y < 0.0 || (D.Y == 0.0 && D.X > 0.0);
		}

		struct FRasterTriangle
		{
			FVector2d V[3];
			/** Original corner of each of V. */
			int32 Corner[3] = { 0, 1, 2 };
			bool bTopLeft[3] = { false, false, false };
			double InvArea = 0.0;
			int32 MinX = 0;
			int32 MaxX = -1;
			int32 MinY = 0;
			int32 MaxY = -1;
		};

		/**
		 * Calls InFunction(Triangle, X, Y, Weights) for each pixel centre covered by a triangle, triangles in order per pixel.
		 * Weights are the barycentric weights of the triangle's corners 0, 1, 2.
		 */
		template <typename FunctionType>
		static void ForEachCoveredPixel(int32 InResolution, TConstArrayView<FVector4f> InCorners, bool bInPositionFromSource, FunctionType&& InFunction)
		{
			const int32 NumTriangles = InCorners.Num() / 3;
			const int32 NumBands = FMath::DivideAndRoundUp(InResolution, RasterBandRows);
			TArray<FRasterTriangle> Triangles;
			Triangles.SetNum(NumTriangles);
			TArray<TArray<int32>> Bands;
			Bands.SetNum(NumBands);

			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				FRasterTriangle& Triangle = Triangles[TriangleIndex];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const FVector4f& Packed = InCorners[TriangleIndex * 3 + Corner];
					const FVector2d UV = bInPositionFromSource ? FVector2d(Packed.Z, Packed.W) : FVector2d(Packed.X, Packed.Y);
					Triangle.V[Corner] = FVector2d(
						FMath::RoundToDouble(UV.X * InResolution * SubPixelSteps) / SubPixelSteps,
						FMath::RoundToDouble(UV.Y * InResolution * SubPixelSteps) / SubPixelSteps);
				}
				double Area = Edge(Triangle.V[0], Triangle.V[1], Triangle.V[2]);
				if (Area == 0.0 || !FMath::IsFinite(Area))
				{
					continue;
				}
				if (Area < 0.0)
				{
					Swap(Triangle.V[1], Triangle.V[2]);
					Swap(Triangle.Corner[1], Triangle.Corner[2]);
					Area = -Area;
				}
				Triangle.InvArea = 1.0 / Area;
				// Edge i is opposite vertex i: (V1, V2), (V2, V0), (V0, V1).
				Triangle.bTopLeft[0] = IsTopLeft(Triangle.V[1], Triangle.V[2]);
				Triangle.bTopLeft[1] = IsTopLeft(Triangle.V[2], Triangle.V[0]);
				Triangle.bTopLeft[2] = IsTopLeft(Triangle.V[0], Triangle.V[1]);

				const double MinVX = FMath::Min3(Triangle.V[0].X, Triangle.V[1].X, Triangle.V[2].X);
				const double MaxVX = FMath::Max3(Triangle.V[0].X, Triangle.V[1].X, Triangle.V[2].X);
				const double MinVY = FMath::Min3(Triangle.V[0].Y, Triangle.V[1].Y, Triangle.V[2].Y);
				const double MaxVY = FMath::Max3(Triangle.V[0].Y, Triangle.V[1].Y, Triangle.V[2].Y);
				Triangle.MinX = FMath::Max(0, FMath::FloorToInt32(MinVX - 0.5));
				Triangle.MaxX = FMath::Min(InResolution - 1, FMath::CeilToInt32(MaxVX - 0.5));
				Triangle.MinY = FMath::Max(0, FMath::FloorToInt32(MinVY - 0.5));
				Triangle.MaxY = FMath::Min(InResolution - 1, FMath::CeilToInt32(MaxVY - 0.5));
				if (Triangle.MinX > Triangle.MaxX || Triangle.MinY > Triangle.MaxY)
				{
					continue;
				}
				for (int32 Band = Triangle.MinY / RasterBandRows; Band <= Triangle.MaxY / RasterBandRows; ++Band)
				{
					Bands[Band].Add(TriangleIndex);
				}
			}

			ParallelFor(NumBands, [&](int32 InBand)
			{
				const int32 BandMinY = InBand * RasterBandRows;
				const int32 BandMaxY = FMath::Min(InResolution - 1, BandMinY + RasterBandRows - 1);
				for (const int32 TriangleIndex : Bands[InBand])
				{
					const FRasterTriangle& Triangle = Triangles[TriangleIndex];
					for (int32 Y = FMath::Max(BandMinY, Triangle.MinY); Y <= FMath::Min(BandMaxY, Triangle.MaxY); ++Y)
					{
						for (int32 X = Triangle.MinX; X <= Triangle.MaxX; ++X)
						{
							const FVector2d P(X + 0.5, Y + 0.5);
							const double W0 = Edge(Triangle.V[1], Triangle.V[2], P);
							const double W1 = Edge(Triangle.V[2], Triangle.V[0], P);
							const double W2 = Edge(Triangle.V[0], Triangle.V[1], P);
							const bool bInside = (W0 > 0.0 || (W0 == 0.0 && Triangle.bTopLeft[0]))
								&& (W1 > 0.0 || (W1 == 0.0 && Triangle.bTopLeft[1]))
								&& (W2 > 0.0 || (W2 == 0.0 && Triangle.bTopLeft[2]));
							if (bInside)
							{
								double Weights[3];
								Weights[Triangle.Corner[0]] = W0 * Triangle.InvArea;
								Weights[Triangle.Corner[1]] = W1 * Triangle.InvArea;
								Weights[Triangle.Corner[2]] = W2 * Triangle.InvArea;
								InFunction(TriangleIndex, X, Y, Weights);
							}
						}
					}
				}
			});
		}

		/** Bilinear, clamp-addressed sample of a square float grid (texel centres at (i + 0.5) / Resolution). */
		template <typename ValueType>
		static ValueType SampleGrid(const TArray<ValueType>& InValues, int32 InResolution, float InU, float InV)
		{
			const float X = InU * InResolution - 0.5f;
			const float Y = InV * InResolution - 0.5f;
			const int32 X0 = FMath::FloorToInt32(X);
			const int32 Y0 = FMath::FloorToInt32(Y);
			const float FX = X - X0;
			const float FY = Y - Y0;
			const int32 Xa = FMath::Clamp(X0, 0, InResolution - 1);
			const int32 Xb = FMath::Clamp(X0 + 1, 0, InResolution - 1);
			const int32 Ya = FMath::Clamp(Y0, 0, InResolution - 1);
			const int32 Yb = FMath::Clamp(Y0 + 1, 0, InResolution - 1);
			const ValueType Top = InValues[Ya * InResolution + Xa] * (1.0f - FX) + InValues[Ya * InResolution + Xb] * FX;
			const ValueType Bottom = InValues[Yb * InResolution + Xa] * (1.0f - FX) + InValues[Yb * InResolution + Xb] * FX;
			return Top * (1.0f - FY) + Bottom * FY;
		}
	}

	void FAccumulators::Reset(int32 InResolution)
	{
		Resolution = InResolution;
		const int32 NumPixels = InResolution * InResolution;
		Accum.SetNumUninitialized(NumPixels);
		Max.SetNumUninitialized(NumPixels);
		FMemory::Memzero(Accum.GetData(), Accum.Num() * sizeof(FVector4f));
		FMemory::Memzero(Max.GetData(), Max.Num() * sizeof(float));
	}

	FLinearColor SampleBilinear(const FImage& InImage, float InU, float InV)
	{
		const TArrayView64<const FLinearColor> Pixels = InImage.AsRGBA32F();
		const int32 Width = InImage.SizeX;
		const int32 Height = InImage.SizeY;
		const float X = InU * Width - 0.5f;
		const float Y = InV * Height - 0.5f;
		const int32 X0 = FMath::FloorToInt32(X);
		const int32 Y0 = FMath::FloorToInt32(Y);
		const float FX = X - X0;
		const float FY = Y - Y0;
		const int32 Xa = FMath::Clamp(X0, 0, Width - 1);
		const int32 Xb = FMath::Clamp(X0 + 1, 0, Width - 1);
		const int32 Ya = FMath::Clamp(Y0, 0, Height - 1);
		const int32 Yb = FMath::Clamp(Y0 + 1, 0, Height - 1);
		const FLinearColor Top = Pixels[Ya * Width + Xa] * (1.0f - FX) + Pixels[Ya * Width + Xb] * FX;
		const FLinearColor Bottom = Pixels[Yb * Width + Xa] * (1.0f - FX) + Pixels[Yb * Width + Xb] * FX;
		return Top * (1.0f - FY) + Bottom * FY;
	}

	void Accumulate(FAccumulators& InOutAccumulators, TConstArrayView<FLayer> InLayers)
	{
		const int32 Resolution = InOutAccumulators.Resolution;
		if (Resolution <= 0 || InLayers.IsEmpty())
		{
			return;
		}

		struct FPreparedLayer
		{
			FIntRect Rect;
			FVector2f Center;
			FVector2f Size;
			float Cos = 1.0f;
			float Sin = 0.0f;
			float Opacity = 1.0f;
			const FImage* Artwork = nullptr;
		};
		TArray<FPreparedLayer> Prepared;
		Prepared.Reserve(InLayers.Num());
		int32 MinY = Resolution;
		int32 MaxY = 0;
		for (const FLayer& Layer : InLayers)
		{
			const FIntRect Rect = UE::CharacterEditTools::Shaders::GetTattooLayerPixelRect(Layer.Center, Layer.Size, Layer.AngleRadians, Resolution);
			if (!Layer.Artwork || Layer.Artwork->SizeX <= 0 || Layer.Artwork->SizeY <= 0 || Rect.Area() <= 0 || Layer.Opacity <= 0.0f)
			{
				continue;
			}
			Prepared.Add({ Rect, Layer.Center, Layer.Size, FMath::Cos(Layer.AngleRadians), FMath::Sin(Layer.AngleRadians), Layer.Opacity, Layer.Artwork });
			MinY = FMath::Min(MinY, Rect.Min.Y);
			MaxY = FMath::Max(MaxY, Rect.Max.Y);
		}
		if (Prepared.IsEmpty())
		{
			return;
		}

		const float InvResolution = 1.0f / Resolution;
		ParallelFor(MaxY - MinY, [&](int32 InRowOffset)
		{
			const int32 Y = MinY + InRowOffset;
			const float V = (Y + 0.5f) * InvResolution;
			FVector4f* AccumRow = InOutAccumulators.Accum.GetData() + static_cast<int64>(Y) * Resolution;
			float* MaxRow = InOutAccumulators.Max.GetData() + static_cast<int64>(Y) * Resolution;
			for (const FPreparedLayer& Layer : Prepared)
			{
				if (Y < Layer.Rect.Min.Y || Y >= Layer.Rect.Max.Y)
				{
					continue;
				}
				for (int32 X = Layer.Rect.Min.X; X < Layer.Rect.Max.X; ++X)
				{
					const float U = (X + 0.5f) * InvResolution;
					const float PX = U - Layer.Center.X;
					const float PY = V - Layer.Center.Y;
					const float QX = (Layer.Cos * PX + Layer.Sin * PY) / Layer.Size.X + 0.5f;
					const float QY = (-Layer.Sin * PX + Layer.Cos * PY) / Layer.Size.Y + 0.5f;
					if (QX < 0.0f || QX > 1.0f || QY < 0.0f || QY > 1.0f)
					{
						continue;
					}
					const FLinearColor Sample = SampleBilinear(*Layer.Artwork, FMath::Clamp(QX, 0.0f, 1.0f), FMath::Clamp(QY, 0.0f, 1.0f));
					const float A = FMath::Clamp(Sample.A * Layer.Opacity, 0.0f, 1.0f);
					FVector4f& Accum = AccumRow[X];
					Accum.X = Sample.R * A + Accum.X * (1.0f - A);
					Accum.Y = Sample.G * A + Accum.Y * (1.0f - A);
					Accum.Z = Sample.B * A + Accum.Z * (1.0f - A);
					Accum.W = A + Accum.W * (1.0f - A);
					MaxRow[X] = FMath::Max(MaxRow[X], A);
				}
			}
		});
	}

	void RasterizeCoverage(int32 InResolution, TConstArrayView<FVector4f> InCorners, bool bInUseSourceUV, TArray<uint32>& OutIds)
	{
		OutIds.SetNumZeroed(InResolution * InResolution);
		uint32* Ids = OutIds.GetData();
		Private::ForEachCoveredPixel(InResolution, InCorners, bInUseSourceUV, [Ids, InResolution](int32, int32 InX, int32 InY, const double*)
		{
			const uint32 Id = static_cast<uint32>(InY) * InResolution + InX + 1;
			Ids[Id - 1] = Id;
		});
	}

	void Dilate(int32 InResolution, TArray<uint32>& InOutIds, int32 InSteps)
	{
		InSteps = FMath::Clamp(InSteps, 0, UE::CharacterEditTools::Shaders::MaxTattooGutterPixels);
		TArray<uint32> Next;
		Next.SetNumUninitialized(InOutIds.Num());
		for (int32 Step = 0; Step < InSteps; ++Step)
		{
			const uint32* In = InOutIds.GetData();
			uint32* Out = Next.GetData();
			ParallelFor(InResolution, [In, Out, InResolution](int32 InY)
			{
				for (int32 X = 0; X < InResolution; ++X)
				{
					const int32 Index = InY * InResolution + X;
					uint32 Id = In[Index];
					if (Id == 0)
					{
						if (X > 0 && In[Index - 1] != 0)
						{
							Id = In[Index - 1];
						}
						else if (X + 1 < InResolution && In[Index + 1] != 0)
						{
							Id = In[Index + 1];
						}
						else if (InY > 0 && In[Index - InResolution] != 0)
						{
							Id = In[Index - InResolution];
						}
						else if (InY + 1 < InResolution && In[Index + InResolution] != 0)
						{
							Id = In[Index + InResolution];
						}
					}
					Out[Index] = Id;
				}
			});
			Swap(InOutIds, Next);
		}
	}

	void Gather(TConstArrayView<uint32> InIds, const FAccumulators& InSource, FAccumulators& OutAccumulators)
	{
		const int32 Resolution = InSource.Resolution;
		OutAccumulators.Resolution = Resolution;
		OutAccumulators.Accum.SetNumUninitialized(Resolution * Resolution);
		OutAccumulators.Max.SetNumUninitialized(Resolution * Resolution);
		ParallelFor(Resolution, [&](int32 InY)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const int32 Index = InY * Resolution + X;
				const uint32 Id = InIds[Index];
				OutAccumulators.Accum[Index] = Id != 0 ? InSource.Accum[Id - 1] : FVector4f::Zero();
				OutAccumulators.Max[Index] = Id != 0 ? InSource.Max[Id - 1] : 0.0f;
			}
		});
	}

	void Transfer(TConstArrayView<FVector4f> InCorners, const FAccumulators& InSource, FAccumulators& OutAccumulators)
	{
		const int32 Resolution = OutAccumulators.Resolution > 0 ? OutAccumulators.Resolution : InSource.Resolution;
		OutAccumulators.Reset(Resolution);
		const int32 SourceResolution = InSource.Resolution;
		const float HalfTexel = 0.5f / SourceResolution;
		FVector4f* OutAccum = OutAccumulators.Accum.GetData();
		float* OutMax = OutAccumulators.Max.GetData();
		Private::ForEachCoveredPixel(Resolution, InCorners, /*bInPositionFromSource*/ false,
			[&InCorners, &InSource, OutAccum, OutMax, Resolution, SourceResolution, HalfTexel](int32 InTriangle, int32 InX, int32 InY, const double* InWeights)
			{
				const FVector4f& A = InCorners[InTriangle * 3 + 0];
				const FVector4f& B = InCorners[InTriangle * 3 + 1];
				const FVector4f& C = InCorners[InTriangle * 3 + 2];
				const float U = static_cast<float>(InWeights[0] * A.Z + InWeights[1] * B.Z + InWeights[2] * C.Z);
				const float V = static_cast<float>(InWeights[0] * A.W + InWeights[1] * B.W + InWeights[2] * C.W);
				const float ClampedU = FMath::Clamp(U, HalfTexel, 1.0f - HalfTexel);
				const float ClampedV = FMath::Clamp(V, HalfTexel, 1.0f - HalfTexel);
				const int32 Index = InY * Resolution + InX;
				OutAccum[Index] = Private::SampleGrid(InSource.Accum, SourceResolution, ClampedU, ClampedV);
				OutMax[Index] = Private::SampleGrid(InSource.Max, SourceResolution, ClampedU, ClampedV);
			});
	}

	void Resolve(const FAccumulators& InAccumulators, FMaps& OutMaps)
	{
		const int32 Resolution = InAccumulators.Resolution;
		OutMaps.Resolution = Resolution;
		OutMaps.Color.SetNumUninitialized(Resolution * Resolution);
		OutMaps.Alpha.SetNumUninitialized(Resolution * Resolution);
		ParallelFor(Resolution, [&](int32 InY)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const int32 Index = InY * Resolution + X;
				const FVector4f& PW = InAccumulators.Accum[Index];
				const float M = InAccumulators.Max[Index];
				const float InvW = PW.W > 0.0f ? 1.0f / FMath::Max(PW.W, 1e-20f) : 0.0f;
				OutMaps.Color[Index] = FLinearColor(PW.X * InvW, PW.Y * InvW, PW.Z * InvW, M);
				OutMaps.Alpha[Index] = FLinearColor(M, M, M, M);
			}
		});
	}

	void Merge(const FAccumulators& InContribution, FAccumulators& InOutAccumulators)
	{
		const int32 Resolution = InOutAccumulators.Resolution;
		if (Resolution <= 0 || InContribution.Resolution != Resolution)
		{
			return;
		}
		ParallelFor(Resolution, [&](int32 InY)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const int32 Index = InY * Resolution + X;
				const FVector4f& C = InContribution.Accum[Index];
				FVector4f& Previous = InOutAccumulators.Accum[Index];
				const float Keep = 1.0f - FMath::Clamp(C.W, 0.0f, 1.0f);
				Previous = FVector4f(C.X + Previous.X * Keep, C.Y + Previous.Y * Keep, C.Z + Previous.Z * Keep, C.W + Previous.W * Keep);
				InOutAccumulators.Max[Index] = FMath::Max(InOutAccumulators.Max[Index], InContribution.Max[Index]);
			}
		});
	}

	void Resample(const FAccumulators& InSource, int32 InOutputSize, FAccumulators& OutAccumulators)
	{
		OutAccumulators.Reset(InOutputSize);
		const int32 SourceResolution = InSource.Resolution;
		if (SourceResolution <= 0 || InOutputSize <= 0)
		{
			return;
		}
		ParallelFor(InOutputSize, [&](int32 InY)
		{
			const float V = (InY + 0.5f) / InOutputSize;
			for (int32 X = 0; X < InOutputSize; ++X)
			{
				const float U = (X + 0.5f) / InOutputSize;
				const int32 Index = InY * InOutputSize + X;
				OutAccumulators.Accum[Index] = Private::SampleGrid(InSource.Accum, SourceResolution, U, V);
				OutAccumulators.Max[Index] = Private::SampleGrid(InSource.Max, SourceResolution, U, V);
			}
		});
	}

	float StampAlpha(float InSourceAlpha, float InOpacity, float InMinFacing, float InFacing)
	{
		const float T = FMath::Clamp((InFacing - InMinFacing) / UE::CharacterEditTools::Shaders::TattooStampFacingFeather, 0.0f, 1.0f);
		return FMath::Clamp(InSourceAlpha * InOpacity, 0.0f, 1.0f) * (T * T * (3.0f - 2.0f * T));
	}

	namespace Private
	{
		static void BlendStamp(FVector4f& InOutAccum, float& InOutMax, const FLinearColor& InSample, float InAlpha)
		{
			InOutAccum.X = InSample.R * InAlpha + InOutAccum.X * (1.0f - InAlpha);
			InOutAccum.Y = InSample.G * InAlpha + InOutAccum.Y * (1.0f - InAlpha);
			InOutAccum.Z = InSample.B * InAlpha + InOutAccum.Z * (1.0f - InAlpha);
			InOutAccum.W = InAlpha + InOutAccum.W * (1.0f - InAlpha);
			InOutMax = FMath::Max(InOutMax, InAlpha);
		}

		/** Projector attributes (u, v, depth, facing) of a surface vertex. */
		static FVector4f ProjectVertex(const UE::CharacterEditTools::Tattoo::Stamps::FProjectorRows& InRows, const FCharacterTattooBuilderStampSurfaceGeometry& InGeometry, int32 InVertex)
		{
			const FVector3f P = InRows.Project(InGeometry.GetPosition(InVertex));
			return FVector4f(P.X, P.Y, P.Z, FVector3f::DotProduct(InGeometry.GetNormal(InVertex), InRows.Normal));
		}

		static bool IsInsideProjector(const FVector4f& InProjector, float InMinFacing)
		{
			return InProjector.X >= 0.0f && InProjector.X <= 1.0f && InProjector.Y >= 0.0f && InProjector.Y <= 1.0f && InProjector.Z >= -1.0f && InProjector.Z <= 1.0f
				&& InProjector.W >= InMinFacing && InProjector.W <= 1.000001f;
		}

		static float LoadDepth(const TArray<float>& InDepth, int32 InResolution, int32 InX, int32 InY)
		{
			return InDepth[FMath::Clamp(InY, 0, InResolution - 1) * InResolution + FMath::Clamp(InX, 0, InResolution - 1)] * 2.0f - 1.0f;
		}
	}

	void RasterStampPatch(FAccumulators& InOutAccumulators, const FCharacterTattooBuilderStampPatch& InPatch, const FImage& InArtwork, float InOpacity, float InMinFacing)
	{
		const int32 Resolution = InOutAccumulators.Resolution;
		const int32 NumCorners = FMath::Min(InPatch.ProjectorCorners.Num(), InPatch.TargetUVs.Num()) / 3 * 3;
		if (Resolution <= 0 || NumCorners <= 0)
		{
			return;
		}
		TArray<FVector4f> Corners;
		Corners.SetNumUninitialized(NumCorners);
		for (int32 Index = 0; Index < NumCorners; ++Index)
		{
			Corners[Index] = FVector4f(InPatch.TargetUVs[Index].X, InPatch.TargetUVs[Index].Y, 0.0f, 0.0f);
		}
		FVector4f* Accum = InOutAccumulators.Accum.GetData();
		float* Max = InOutAccumulators.Max.GetData();
		const FVector4f* Projector = InPatch.ProjectorCorners.GetData();
		Private::ForEachCoveredPixel(Resolution, Corners, /*bInPositionFromSource*/ false,
			[&](int32 InTriangle, int32 InX, int32 InY, const double* InWeights)
			{
				const FVector4f& A = Projector[InTriangle * 3 + 0];
				const FVector4f& B = Projector[InTriangle * 3 + 1];
				const FVector4f& C = Projector[InTriangle * 3 + 2];
				const float U = static_cast<float>(InWeights[0] * A.X + InWeights[1] * B.X + InWeights[2] * C.X);
				const float V = static_cast<float>(InWeights[0] * A.Y + InWeights[1] * B.Y + InWeights[2] * C.Y);
				const float Facing = static_cast<float>(InWeights[0] * A.W + InWeights[1] * B.W + InWeights[2] * C.W);
				const FLinearColor Sample = SampleBilinear(InArtwork, FMath::Clamp(U, 0.0f, 1.0f), FMath::Clamp(V, 0.0f, 1.0f));
				const int32 Index = InY * Resolution + InX;
				Private::BlendStamp(Accum[Index], Max[Index], Sample, StampAlpha(Sample.A, InOpacity, InMinFacing, Facing));
			});
	}

	void RasterStampDepth(int32 InResolution, TConstArrayView<FVector3f> InOccluderPositions, const FCharacterTattooBuilderStampProjector& InProjector, TArray<float>& OutDepth)
	{
		OutDepth.SetNumZeroed(InResolution * InResolution);
		const int32 NumTriangles = InOccluderPositions.Num() / 3;
		if (InResolution <= 0 || NumTriangles <= 0)
		{
			return;
		}
		const UE::CharacterEditTools::Tattoo::Stamps::FProjectorRows Rows = UE::CharacterEditTools::Tattoo::Stamps::MakeProjectorRows(InProjector);
		TArray<FVector4f> Corners;
		Corners.SetNumUninitialized(NumTriangles * 3);
		TArray<float> Slopes;
		Slopes.SetNumUninitialized(NumTriangles);
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			FVector3d Pixel[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector3f P = Rows.Project(InOccluderPositions[Triangle * 3 + Corner]);
				const float Z = P.Z * 0.5f + 0.5f;
				Corners[Triangle * 3 + Corner] = FVector4f(P.X, P.Y, Z, 0.0f);
				Pixel[Corner] = FVector3d(P.X * InResolution, P.Y * InResolution, Z);
			}
			// Plane gradient of z per depth texel: the ddx/ddy of the GPU depth pass.
			const FVector3d E1 = Pixel[1] - Pixel[0];
			const FVector3d E2 = Pixel[2] - Pixel[0];
			const double Det = E1.X * E2.Y - E2.X * E1.Y;
			double Slope = 0.0;
			if (FMath::Abs(Det) > UE_DOUBLE_SMALL_NUMBER)
			{
				const double DzDx = (E1.Z * E2.Y - E2.Z * E1.Y) / Det;
				const double DzDy = (E2.Z * E1.X - E1.Z * E2.X) / Det;
				Slope = 0.5 * (FMath::Abs(DzDx) + FMath::Abs(DzDy));
			}
			Slopes[Triangle] = static_cast<float>(FMath::Min(Slope, 0.025));
		}
		float* Depth = OutDepth.GetData();
		Private::ForEachCoveredPixel(InResolution, Corners, /*bInPositionFromSource*/ false,
			[&](int32 InTriangle, int32 InX, int32 InY, const double* InWeights)
			{
				const float Z = static_cast<float>(InWeights[0] * Corners[InTriangle * 3].Z + InWeights[1] * Corners[InTriangle * 3 + 1].Z + InWeights[2] * Corners[InTriangle * 3 + 2].Z);
				if (Z < 0.0f || Z > 1.0f)
				{
					return;
				}
				float& Texel = Depth[InY * InResolution + InX];
				Texel = FMath::Max(Texel, FMath::Clamp(Z - Slopes[InTriangle], 0.0f, 1.0f));
			});
	}

	void RasterStampProjector(FAccumulators& InOutAccumulators, const FCharacterTattooBuilderStampSurfaceGeometry& InGeometry, TConstArrayView<int32> InTriangles,
		const TArray<float>& InDepth, int32 InDepthResolution, float InBias, const FCharacterTattooBuilderStampProjector& InProjector, const FImage& InArtwork,
		float InOpacity, float InMinFacing, TArray<uint8>* OutEdgeMask, int32 InEdgeTexels)
	{
		const int32 Resolution = InOutAccumulators.Resolution;
		if (Resolution <= 0 || InTriangles.IsEmpty() || InDepthResolution <= 0 || InDepth.Num() != InDepthResolution * InDepthResolution)
		{
			return;
		}
		const UE::CharacterEditTools::Tattoo::Stamps::FProjectorRows Rows = UE::CharacterEditTools::Tattoo::Stamps::MakeProjectorRows(InProjector);
		TArray<FVector4f> Corners;
		TArray<FVector4f> Projected;
		Corners.Reserve(InTriangles.Num() * 3);
		Projected.Reserve(InTriangles.Num() * 3);
		for (const int32 Triangle : InTriangles)
		{
			if (Triangle < 0 || Triangle >= InGeometry.GetNumTriangles())
			{
				continue;
			}
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vertex = static_cast<int32>(InGeometry.Indices[Triangle * 3 + Corner]);
				const FVector2f UV = InGeometry.GetUV(Vertex);
				Corners.Add(FVector4f(UV.X, UV.Y, 0.0f, 0.0f));
				Projected.Add(Private::ProjectVertex(Rows, InGeometry, Vertex));
			}
		}
		// Depth gradient of each triangle over projector (u, v): the edge mask compares the receiver's own plane with the neighbour texels,
		// so steep receivers don't count as occlusion edges.
		TArray<FVector2f> DepthGradients;
		TArray<bool> bHasGradient;
		if (OutEdgeMask)
		{
			OutEdgeMask->SetNumZeroed(Resolution * Resolution);
			const int32 NumDrawn = Projected.Num() / 3;
			DepthGradients.SetNumZeroed(NumDrawn);
			bHasGradient.SetNumZeroed(NumDrawn);
			for (int32 Triangle = 0; Triangle < NumDrawn; ++Triangle)
			{
				const FVector4f& A = Projected[Triangle * 3];
				const FVector4f E1 = Projected[Triangle * 3 + 1] - A;
				const FVector4f E2 = Projected[Triangle * 3 + 2] - A;
				const double Det = double(E1.X) * E2.Y - double(E2.X) * E1.Y;
				if (FMath::Abs(Det) > 1e-12)
				{
					DepthGradients[Triangle] = FVector2f(static_cast<float>((double(E1.Z) * E2.Y - double(E2.Z) * E1.Y) / Det),
						static_cast<float>((double(E2.Z) * E1.X - double(E1.Z) * E2.X) / Det));
					bHasGradient[Triangle] = true;
				}
			}
		}
		FVector4f* Accum = InOutAccumulators.Accum.GetData();
		float* Max = InOutAccumulators.Max.GetData();
		uint8* Edges = OutEdgeMask ? OutEdgeMask->GetData() : nullptr;
		Private::ForEachCoveredPixel(Resolution, Corners, /*bInPositionFromSource*/ false,
			[&](int32 InTriangle, int32 InX, int32 InY, const double* InWeights)
			{
				const FVector4f& A = Projected[InTriangle * 3 + 0];
				const FVector4f& B = Projected[InTriangle * 3 + 1];
				const FVector4f& C = Projected[InTriangle * 3 + 2];
				const FVector4f P(
					static_cast<float>(InWeights[0] * A.X + InWeights[1] * B.X + InWeights[2] * C.X),
					static_cast<float>(InWeights[0] * A.Y + InWeights[1] * B.Y + InWeights[2] * C.Y),
					static_cast<float>(InWeights[0] * A.Z + InWeights[1] * B.Z + InWeights[2] * C.Z),
					static_cast<float>(InWeights[0] * A.W + InWeights[1] * B.W + InWeights[2] * C.W));
				if (!Private::IsInsideProjector(P, InMinFacing))
				{
					return;
				}
				const int32 TexelX = FMath::Min(static_cast<int32>(P.X * InDepthResolution), InDepthResolution - 1);
				const int32 TexelY = FMath::Min(static_cast<int32>(P.Y * InDepthResolution), InDepthResolution - 1);
				const bool bVisible = P.Z >= Private::LoadDepth(InDepth, InDepthResolution, TexelX, TexelY) - InBias;
				const int32 Index = InY * Resolution + InX;
				if (Edges && bHasGradient[InTriangle])
				{
					const FVector2f Gradient = DepthGradients[InTriangle];
					for (int32 DY = -InEdgeTexels; DY <= InEdgeTexels && !Edges[Index]; ++DY)
					{
						for (int32 DX = -InEdgeTexels; DX <= InEdgeTexels; ++DX)
						{
							const float DU = (TexelX + DX + 0.5f) / InDepthResolution - P.X;
							const float DV = (TexelY + DY + 0.5f) / InDepthResolution - P.Y;
							const float NeighbourDepth = P.Z + Gradient.X * DU + Gradient.Y * DV;
							if ((NeighbourDepth >= Private::LoadDepth(InDepth, InDepthResolution, TexelX + DX, TexelY + DY) - InBias) != bVisible)
							{
								Edges[Index] = 1;
								break;
							}
						}
					}
				}
				if (!bVisible)
				{
					return;
				}
				const FLinearColor Sample = SampleBilinear(InArtwork, P.X, P.Y);
				Private::BlendStamp(Accum[Index], Max[Index], Sample, StampAlpha(Sample.A, InOpacity, InMinFacing, P.W));
			});
	}
}

#if WITH_EDITORONLY_DATA
namespace UE::CharacterEditTools::Tattoo::CPU::Private
{
	/** Matches texture-build color adjustment on the CPU reference image before it is sampled. */
	static void ApplySourceTextureBuildAdjustments(const UTexture& InTexture, FImage& InOutImage)
	{
		const FTextureBuildData& BuildData = InTexture.GetPartial<FTextureBuildData>();
		const float AdjustBrightness = BuildData.AdjustBrightness;
		const float AdjustBrightnessCurve = BuildData.AdjustBrightnessCurve;
		const float AdjustSaturation = BuildData.AdjustSaturation;
		const float AdjustVibrance = BuildData.AdjustVibrance;
		const float AdjustRGBCurve = BuildData.AdjustRGBCurve;
		const float AdjustHueSetting = BuildData.AdjustHue;
		const float AdjustMinAlpha = BuildData.AdjustMinAlpha;
		const float AdjustMaxAlpha = BuildData.AdjustMaxAlpha;
		const bool bUseNewMipFilter = BuildData.bUseNewMipFilter;
		const bool bHDRSource = InTexture.HasHDRSource(0);

		const bool bAdjustBrightnessCurve = !FMath::IsNearlyEqual(AdjustBrightnessCurve, 1.0f, UE_KINDA_SMALL_NUMBER) && AdjustBrightnessCurve != 0.0f;
		const bool bAdjustVibrance = !FMath::IsNearlyZero(AdjustVibrance, UE_KINDA_SMALL_NUMBER);
		const bool bAdjustRGBCurve = !FMath::IsNearlyEqual(AdjustRGBCurve, 1.0f, UE_KINDA_SMALL_NUMBER) && AdjustRGBCurve != 0.0f;
		const bool bAdjustSaturation = AdjustSaturation != 1.0f || bAdjustVibrance;
		const bool bAdjustValue = AdjustBrightness != 1.0f || bAdjustBrightnessCurve;
		const bool bAdjustNeeded = !FMath::IsNearlyEqual(AdjustBrightness, 1.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustBrightnessCurve, 1.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustSaturation, 1.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustVibrance, 0.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustRGBCurve, 1.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustHueSetting, 0.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustMinAlpha, 0.0f, UE_KINDA_SMALL_NUMBER)
			|| !FMath::IsNearlyEqual(AdjustMaxAlpha, 1.0f, UE_KINDA_SMALL_NUMBER)
			|| BuildData.bChromaKeyTexture;
		if (!bAdjustNeeded)
		{
			return;
		}

		float AdjustHue = AdjustHueSetting;
		if (!bUseNewMipFilter && AdjustHue != 0.0f && (AdjustHue < 0.0f || AdjustHue > 360.0f))
		{
			AdjustHue = FMath::Fmod(AdjustHue, 360.0f);
			if (AdjustHue < 0.0f)
			{
				AdjustHue += 360.0f;
			}
		}

		const FLinearColor ChromaKeyColor(BuildData.ChromaKeyColor);
		const float ChromaKeyThreshold = BuildData.ChromaKeyThreshold + UE_SMALL_NUMBER;
		const int64 PixelCount = int64(InOutImage.SizeX) * int64(InOutImage.SizeY);
		FLinearColor* const Colors = reinterpret_cast<FLinearColor*>(InOutImage.RawData.GetData());
		for (int64 PixelIndex = 0; PixelIndex < PixelCount; ++PixelIndex)
		{
			if (BuildData.bChromaKeyTexture && Colors[PixelIndex].Equals(ChromaKeyColor, ChromaKeyThreshold))
			{
				// The legacy build still runs the adjustments on keyed texels (their alpha becomes AdjustMinAlpha); the new one doesn't.
				Colors[PixelIndex] = FLinearColor::Transparent;
				if (bUseNewMipFilter)
				{
					continue;
				}
			}

			FLinearColor OriginalColor = Colors[PixelIndex];
			if (!bHDRSource)
			{
				if (bUseNewMipFilter)
				{
					OriginalColor.R = FMath::Clamp(OriginalColor.R, 0.0f, 1.0f);
					OriginalColor.G = FMath::Clamp(OriginalColor.G, 0.0f, 1.0f);
					OriginalColor.B = FMath::Clamp(OriginalColor.B, 0.0f, 1.0f);
				}
			}
			else if (bUseNewMipFilter)
			{
				OriginalColor.R = FMath::Max(OriginalColor.R, 0.0f);
				OriginalColor.G = FMath::Max(OriginalColor.G, 0.0f);
				OriginalColor.B = FMath::Max(OriginalColor.B, 0.0f);
			}

			FLinearColor HSVColor = OriginalColor.LinearRGBToHSV();
			float PixelHue = HSVColor.R;
			float PixelSaturation = HSVColor.G;
			float PixelValue = HSVColor.B;
			const float OriginalLuminance = PixelValue;

			if (bAdjustValue)
			{
				PixelValue *= AdjustBrightness;
				if (bAdjustBrightnessCurve)
				{
					PixelValue = FMath::Pow(PixelValue, AdjustBrightnessCurve);
				}
				if (!bHDRSource)
				{
					PixelValue = FMath::Clamp(PixelValue, 0.0f, 1.0f);
				}
			}

			if (bAdjustSaturation)
			{
				if (bAdjustVibrance)
				{
					const float InvSaturation = 1.0f - PixelSaturation;
					const float InvSaturationRaised = bUseNewMipFilter
						? InvSaturation * InvSaturation * InvSaturation * InvSaturation * InvSaturation
						: FMath::Pow(InvSaturation, 5.0f);
					const float HalfVibrance = FMath::Clamp(AdjustVibrance, 0.0f, 1.0f) * 0.5f;
					PixelSaturation += HalfVibrance * InvSaturationRaised;
				}
				PixelSaturation *= AdjustSaturation;
				if (!bUseNewMipFilter)
				{
					PixelSaturation = FMath::Clamp(PixelSaturation, 0.0f, 1.0f);
				}
			}

			if (bUseNewMipFilter || AdjustHue != 0.0f)
			{
				PixelHue += AdjustHue;
			}
			HSVColor = FLinearColor(PixelHue, PixelSaturation, PixelValue);
			FLinearColor LinearColor = HSVColor.HSVToLinearRGB();

			if (bAdjustRGBCurve)
			{
				LinearColor.R = FMath::Pow(LinearColor.R, AdjustRGBCurve);
				LinearColor.G = FMath::Pow(LinearColor.G, AdjustRGBCurve);
				LinearColor.B = FMath::Pow(LinearColor.B, AdjustRGBCurve);
			}
			if (!bUseNewMipFilter && bHDRSource)
			{
				const float MaxRGB = OriginalLuminance > 1.0f ? OriginalLuminance : 1.0f;
				LinearColor.R = FMath::Clamp(LinearColor.R, 0.0f, MaxRGB);
				LinearColor.G = FMath::Clamp(LinearColor.G, 0.0f, MaxRGB);
				LinearColor.B = FMath::Clamp(LinearColor.B, 0.0f, MaxRGB);
			}
			const float OriginalAlpha = bUseNewMipFilter ? FMath::Clamp(OriginalColor.A, 0.0f, 1.0f) : OriginalColor.A;
			LinearColor.A = FMath::Lerp(AdjustMinAlpha, AdjustMaxAlpha, OriginalAlpha);
			Colors[PixelIndex] = LinearColor;
		}
	}
}
#endif

bool FCharacterTattooBuilderDefaultArtworkReader::ReadLinear(UTexture* InTexture, FImage& OutImage) const
{
#if WITH_EDITORONLY_DATA
	if (!InTexture || !InTexture->GetPartial<FTextureBuildData>().Source.IsValid())
	{
		return false;
	}
	FImage Mip;
	if (!InTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(Mip, /*BlockIndex*/ 0, /*LayerIndex*/ 0, /*MipIndex*/ 0))
	{
		return false;
	}
	Mip.CopyTo(OutImage, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	UE::CharacterEditTools::Tattoo::CPU::Private::ApplySourceTextureBuildAdjustments(*InTexture, OutImage);
	return true;
#else
	return false;
#endif
}

void FCharacterTattooBuilderInMemoryArtworkReader::Add(const UTexture* InTexture, const FImage& InImage)
{
	FImage& Linear = Images.FindOrAdd(FObjectKey(InTexture));
	InImage.CopyTo(Linear, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
}

bool FCharacterTattooBuilderInMemoryArtworkReader::ReadLinear(UTexture* InTexture, FImage& OutImage) const
{
	if (const FImage* Image = Images.Find(FObjectKey(InTexture)))
	{
		Image->CopyTo(OutImage);
		return true;
	}
	return false;
}

namespace UE::CharacterEditTools::Tattoo::Private
{
	struct FCPUUpload
	{
		FTextureRenderTargetResource* Color = nullptr;
		FTextureRenderTargetResource* Alpha = nullptr;
		UE::CharacterEditTools::Tattoo::CPU::FMaps Maps;
	};

	/** Linear [0, 1] to a UNORM byte, rounded to nearest (as a GPU UNORM store). */
	static uint8 EncodeUNorm8(float InValue)
	{
		return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(InValue, 0.f, 1.f) * 255.f));
	}

	/** Linear [0, 1] to an sRGB byte: the exact OETF of TattooLinearToSrgb, rounded to nearest. */
	static uint8 EncodeSRGB8(float InValue)
	{
		const float L = FMath::Clamp(InValue, 0.f, 1.f);
		const float S = L <= 0.0031308f ? L * 12.92f : 1.055f * FMath::Pow(L, 1.f / 2.4f) - 0.055f;
		return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(S, 0.f, 1.f) * 255.f));
	}

	static bool UploadMap(FRHICommandListImmediate& RHICmdList, FTextureRenderTargetResource* InTarget, const TArray<FLinearColor>& InPixels, int32 InResolution)
	{
		FRHITexture* Texture = InTarget ? InTarget->GetRenderTargetTexture().GetReference() : nullptr;
		if (!Texture)
		{
			return false;
		}
		const FIntVector Size = Texture->GetSizeXYZ();
		if (Size.X != InResolution || Size.Y != InResolution)
		{
			UE_LOGF(LogCharacterTattooBuilderCPU, Warning, "Tattoo CPU compositor: target is %dx%d, the result is %dx%d; not uploaded.",
				Size.X, Size.Y, InResolution, InResolution);
			return false;
		}

		const FUpdateTextureRegion2D Region(0, 0, 0, 0, InResolution, InResolution);
		switch (Texture->GetFormat())
		{
		case PF_FloatRGBA:
		{
			TArray<FFloat16Color> Half;
			Half.SetNumUninitialized(InPixels.Num());
			ParallelFor(InResolution, [&Half, &InPixels, InResolution](int32 InY)
			{
				for (int32 X = 0; X < InResolution; ++X)
				{
					Half[InY * InResolution + X] = FFloat16Color(InPixels[InY * InResolution + X]);
				}
			});
			RHICmdList.UpdateTexture2D(Texture, 0, Region, InResolution * sizeof(FFloat16Color), reinterpret_cast<const uint8*>(Half.GetData()));
			break;
		}
		case PF_A32B32G32R32F:
			RHICmdList.UpdateTexture2D(Texture, 0, Region, InResolution * sizeof(FLinearColor), reinterpret_cast<const uint8*>(InPixels.GetData()));
			break;
		case PF_R8G8B8A8:
		case PF_B8G8R8A8:
		{
			// The GPU resolve's encoding (TattooResolveOutputs): sRGB RGB on an sRGB map, linear A, rounded to nearest.
			const bool bSRGB = EnumHasAnyFlags(Texture->GetFlags(), TexCreate_SRGB);
			const bool bBGRA = Texture->GetFormat() == PF_B8G8R8A8;
			TArray<uint8> Bytes;
			Bytes.SetNumUninitialized(InPixels.Num() * 4);
			ParallelFor(InResolution, [&Bytes, &InPixels, InResolution, bSRGB, bBGRA](int32 InY)
			{
				for (int32 X = 0; X < InResolution; ++X)
				{
					const int32 Index = InY * InResolution + X;
					const FLinearColor& Pixel = InPixels[Index];
					const uint8 R = bSRGB ? EncodeSRGB8(Pixel.R) : EncodeUNorm8(Pixel.R);
					const uint8 G = bSRGB ? EncodeSRGB8(Pixel.G) : EncodeUNorm8(Pixel.G);
					const uint8 B = bSRGB ? EncodeSRGB8(Pixel.B) : EncodeUNorm8(Pixel.B);
					uint8* Out = Bytes.GetData() + int64(Index) * 4;
					Out[0] = bBGRA ? B : R;
					Out[1] = G;
					Out[2] = bBGRA ? R : B;
					Out[3] = EncodeUNorm8(Pixel.A);
				}
			});
			RHICmdList.UpdateTexture2D(Texture, 0, Region, InResolution * 4, Bytes.GetData());
			break;
		}
		case PF_G8:
		case PF_R8:
		{
			// Coverage maps: M (replicated in the pixels' RGBA) in R.
			TArray<uint8> Bytes;
			Bytes.SetNumUninitialized(InPixels.Num());
			ParallelFor(InResolution, [&Bytes, &InPixels, InResolution](int32 InY)
			{
				for (int32 X = 0; X < InResolution; ++X)
				{
					Bytes[InY * InResolution + X] = EncodeUNorm8(InPixels[InY * InResolution + X].R);
				}
			});
			RHICmdList.UpdateTexture2D(Texture, 0, Region, InResolution, Bytes.GetData());
			break;
		}
		default:
			UE_LOGF(LogCharacterTattooBuilderCPU, Warning, "Tattoo CPU compositor: unsupported target format %ls; not uploaded.",
				GPixelFormats[Texture->GetFormat()].Name);
			return false;
		}
		return true;
	}
}

FCharacterTattooBuilderCPUCompositor::FCharacterTattooBuilderCPUCompositor(TSharedPtr<const ICharacterTattooBuilderArtworkReader> InArtworkReader)
	: ArtworkReader(InArtworkReader ? InArtworkReader : MakeShared<FCharacterTattooBuilderDefaultArtworkReader>())
	, bDefaultArtworkReader(!InArtworkReader)
	, Completions(MakeShared<UE::CharacterEditTools::Tattoo::Private::FCompositorCompletions>())
{
}

FCharacterTattooBuilderCPUCompositor::~FCharacterTattooBuilderCPUCompositor()
{
	// Uploads still in flight only touch render-thread resources and the shared completion queue.
}

ECharacterTattooBuilderBackend FCharacterTattooBuilderCPUCompositor::GetBackend() const
{
	return ECharacterTattooBuilderBackend::CPU;
}

const FImage* FCharacterTattooBuilderCPUCompositor::FindOrReadArtwork(UTexture* InTexture)
{
	if (!InTexture)
	{
		return nullptr;
	}
	const FObjectKey Key(InTexture);
	if (FArtworkEntry* Found = ArtworkCache.Find(Key))
	{
		Found->LastUse = ++ArtworkUse;
		return Found->Image.Get();
	}
#if !WITH_EDITORONLY_DATA
	if (bDefaultArtworkReader)
	{
		// Runtime builds composite on the GPU (MakeTattooBuilderCompositor); this backend only runs here when the GPU one can't.
		if (!bReportedNoSourceData)
		{
			bReportedNoSourceData = true;
			UE_LOGF(LogCharacterTattooBuilderCPU, Warning, "Tattoo CPU compositor needs editor source data to read artwork (Texture Source); this build has none, so no layer is composited. The GPU compositor is required at runtime.");
		}
		return nullptr;
	}
#endif
	const TSharedPtr<FImage> Image = MakeShared<FImage>();
	if (!ArtworkReader->ReadLinear(InTexture, *Image) || Image->SizeX <= 0 || Image->SizeY <= 0 || Image->Format != ERawImageFormat::RGBA32F)
	{
		// A failed read is not cached, so a transient failure is retried on the next composite.
		UE_LOGF(LogCharacterTattooBuilderCPU, Warning, "Tattoo CPU compositor: artwork '%ls' could not be read; the composite will fail.",
			*InTexture->GetPathName());
		return nullptr;
	}
	FArtworkEntry& Entry = ArtworkCache.Add(Key);
	Entry.Image = Image;
	Entry.LastUse = ++ArtworkUse;
	return Image.Get();
}

void FCharacterTattooBuilderCPUCompositor::TrimArtworkCache()
{
	constexpr int64 MaxCachedArtworkBytes = 256ll * 1024 * 1024;
	int64 TotalBytes = 0;
	for (const TPair<FObjectKey, FArtworkEntry>& Pair : ArtworkCache)
	{
		TotalBytes += Pair.Value.Image ? Pair.Value.Image->RawData.Num() : 0;
	}
	while (TotalBytes > MaxCachedArtworkBytes && ArtworkCache.Num() > 1)
	{
		const FObjectKey* OldestKey = nullptr;
		uint64 OldestUse = MAX_uint64;
		for (const TPair<FObjectKey, FArtworkEntry>& Pair : ArtworkCache)
		{
			if (Pair.Value.LastUse < OldestUse)
			{
				OldestKey = &Pair.Key;
				OldestUse = Pair.Value.LastUse;
			}
		}
		if (!OldestKey)
		{
			break;
		}
		const FObjectKey KeyToRemove = *OldestKey;
		if (const FArtworkEntry* Entry = ArtworkCache.Find(KeyToRemove))
		{
			TotalBytes -= Entry->Image ? Entry->Image->RawData.Num() : 0;
		}
		ArtworkCache.Remove(KeyToRemove);
	}
}

void FCharacterTattooBuilderCPUCompositor::TrimCoverage(const void* InObject, int32 InResolution)
{
	for (auto It = CoverageCache.CreateIterator(); It; ++It)
	{
		if (!It.Value().Buffers.IsValid() && !It.Value().Mask.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	// The newest MaxCachedResolutions resolutions of an object stay, older ones (a 4K GenerateOutputs) are dropped.
	constexpr int32 MaxCachedResolutions = 2;
	TMap<int32, uint64> Resolutions;
	for (const TPair<FCoverageKey, FCoverageEntry>& Pair : CoverageCache)
	{
		if (Pair.Key.Buffers == InObject)
		{
			uint64& Use = Resolutions.FindOrAdd(Pair.Key.Resolution);
			Use = FMath::Max(Use, Pair.Value.LastUse);
		}
	}
	if (Resolutions.Num() <= MaxCachedResolutions)
	{
		return;
	}
	Resolutions.ValueSort([](uint64 InA, uint64 InB) { return InA > InB; });
	TSet<int32> Keep;
	for (const TPair<int32, uint64>& Pair : Resolutions)
	{
		if (Keep.Num() < MaxCachedResolutions || Pair.Key == InResolution)
		{
			Keep.Add(Pair.Key);
		}
	}
	for (auto It = CoverageCache.CreateIterator(); It; ++It)
	{
		if (It.Key().Buffers == InObject && !Keep.Contains(It.Key().Resolution))
		{
			It.RemoveCurrent();
		}
	}
}

TSharedPtr<const TArray<uint32>> FCharacterTattooBuilderCPUCompositor::FindOrBuildCoverage(const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InBuffers,
	int32 InResolution, int32 InGutter, bool bInSource, double& InOutBuildMs)
{
	const FCoverageKey Key{ InBuffers.Get(), InResolution, InGutter, bInSource };
	if (FCoverageEntry* Entry = CoverageCache.Find(Key))
	{
		if (Entry->Ids && Entry->Buffers.Pin() == InBuffers)
		{
			Entry->LastUse = ++CoverageUse;
			return Entry->Ids;
		}
	}
	const double Start = FPlatformTime::Seconds();
	const TSharedPtr<TArray<uint32>> Ids = MakeShared<TArray<uint32>>();
	UE::CharacterEditTools::Tattoo::CPU::RasterizeCoverage(InResolution, InBuffers->Corners, bInSource, *Ids);
	UE::CharacterEditTools::Tattoo::CPU::Dilate(InResolution, *Ids, InGutter);
	FCoverageEntry& Entry = CoverageCache.Add(Key);
	Entry.Buffers = InBuffers;
	Entry.Ids = Ids;
	Entry.LastUse = ++CoverageUse;
	TrimCoverage(InBuffers.Get(), InResolution);
	InOutBuildMs += (FPlatformTime::Seconds() - Start) * 1000.0;
	return Ids;
}

TSharedPtr<const TArray<uint32>> FCharacterTattooBuilderCPUCompositor::FindOrBuildMaskCoverage(const TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry>& InMask,
	int32 InResolution, int32 InGutter, double& InOutBuildMs)
{
	const FCoverageKey Key{ InMask.Get(), InResolution, InGutter, false };
	if (FCoverageEntry* Entry = CoverageCache.Find(Key))
	{
		if (Entry->Ids && Entry->Mask.Pin() == InMask)
		{
			Entry->LastUse = ++CoverageUse;
			return Entry->Ids;
		}
	}
	const double Start = FPlatformTime::Seconds();
	TArray<FVector4f> Corners;
	Corners.Reserve(InMask->TargetUVs.Num());
	for (const FVector2f& UV : InMask->TargetUVs)
	{
		Corners.Add(FVector4f(UV.X, UV.Y, UV.X, UV.Y));
	}
	const TSharedPtr<TArray<uint32>> Ids = MakeShared<TArray<uint32>>();
	UE::CharacterEditTools::Tattoo::CPU::RasterizeCoverage(InResolution, Corners, /*bInUseSourceUV*/ false, *Ids);
	UE::CharacterEditTools::Tattoo::CPU::Dilate(InResolution, *Ids, InGutter);
	FCoverageEntry& Entry = CoverageCache.Add(Key);
	Entry.Mask = InMask;
	Entry.Ids = Ids;
	Entry.LastUse = ++CoverageUse;
	TrimCoverage(InMask.Get(), InResolution);
	InOutBuildMs += (FPlatformTime::Seconds() - Start) * 1000.0;
	return Ids;
}

bool FCharacterTattooBuilderCPUCompositor::CompositeSurface(const FCharacterTattooBuilderSurfaceRequest& InSurface,
	UE::CharacterEditTools::Tattoo::CPU::FMaps& OutMaps, FCharacterTattooBuilderStageTimings* InOutTimings, int32 InOutputSize, FSurfaceDiagnostics* OutDiagnostics,
	int32 InStampDepthResolution, float InStampDepthBias)
{
	using namespace UE::CharacterEditTools::Tattoo;
	check(IsInGameThread());

	const int32 Resolution = InSurface.Resolution;
	if (Resolution <= 0 || Resolution > 8192)
	{
		return false;
	}

	FCharacterTattooBuilderStageTimings Local;
	Local.CompositeMs = Local.CoverageBuildMs = Local.PadMs = Local.TransferMs = Local.ResolveMs = Local.TotalMs = 0.0;
	Local.StampMs = Local.StampDepthMs = Local.MergeMs = Local.MaskMs = 0.0;
	const double Start = FPlatformTime::Seconds();
	double Mark = Start;
	auto Lap = [&Mark](double& InOutMs)
	{
		const double Now = FPlatformTime::Seconds();
		InOutMs += (Now - Mark) * 1000.0;
		Mark = Now;
	};

	// A Transfer surface without transfer triangles has no correct mesh-UV result for its UV layers: they are dropped (stamps are in UV0).
	const bool bMissingTransfer = InSurface.Transfer.IsSet() && (!InSurface.Transfer->Buffers || InSurface.Transfer->Buffers->GetNumTriangles() <= 0);
	if (bMissingTransfer && !InSurface.Layers.IsEmpty())
	{
		UE_LOGF(LogCharacterTattooBuilderCPU, Warning, "Tattoo CPU compositor: surface %ls asks for a UV transfer without transfer buffers; its UV layers are cleared.",
			*InSurface.Surface.ToString());
	}
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers = InSurface.Transfer.IsSet() && !bMissingTransfer ? InSurface.Transfer->Buffers : nullptr;
	const int32 Gutter = InSurface.Transfer.IsSet() ? FMath::Clamp(InSurface.Transfer->GutterPixels, 0, UE::CharacterEditTools::Shaders::MaxTattooGutterPixels) : 0;

	bool bArtworkReadFailed = false;
	auto ToCpuLayer = [this, &bArtworkReadFailed](const FCharacterTattooBuilderCompositeLayer& InLayer, TArray<CPU::FLayer>& OutLayers)
	{
		if (InLayer.Opacity > 0.0f)
		{
			if (const FImage* Artwork = FindOrReadArtwork(InLayer.Artwork))
			{
				OutLayers.Add({ InLayer.Center, InLayer.Size, InLayer.AngleRadians, InLayer.Opacity, Artwork });
			}
			else if (InLayer.Artwork)
			{
				bArtworkReadFailed = true;
			}
		}
	};

	TArray<Stamps::FContribution> Contributions;
	Stamps::SortContributions(InSurface, Contributions);

	CPU::FAccumulators Accumulators;
	Accumulators.Reset(Resolution);
	TSharedPtr<const TArray<uint32>> SourceIds;
	auto GetSourceIds = [&]()
	{
		if (!SourceIds)
		{
			SourceIds = FindOrBuildCoverage(Buffers, Resolution, Gutter, /*bSource*/ true, Local.CoverageBuildMs);
			Mark = FPlatformTime::Seconds();
		}
		return SourceIds;
	};
	// Transfers one UV run (accumulated in TattooUV) into mesh UV: source pad, transfer raster.
	auto TransferRun = [&](const CPU::FAccumulators& InRun, CPU::FAccumulators& OutTarget)
	{
		const TSharedPtr<const TArray<uint32>> Ids = GetSourceIds();
		CPU::FAccumulators Padded;
		CPU::Gather(*Ids, InRun, Padded);
		Lap(Local.PadMs);
		OutTarget.Resolution = Resolution;
		CPU::Transfer(Buffers->Corners, Padded, OutTarget);
		Lap(Local.TransferMs);
	};

	const bool bFastPath = InSurface.Stamps.IsEmpty();
	if (bFastPath)
	{
		// Stamp-free graph: every UV layer accumulated, then (Transfer) transferred straight into the target accumulators.
		TArray<CPU::FLayer> Layers;
		if (!bMissingTransfer)
		{
			for (const Stamps::FContribution& Contribution : Contributions)
			{
				ToCpuLayer(InSurface.Layers[Contribution.Index], Layers);
			}
		}
		CPU::Accumulate(Accumulators, Layers);
		Lap(Local.CompositeMs);
		if (Buffers)
		{
			CPU::FAccumulators Transferred;
			TransferRun(Accumulators, Transferred);
			Accumulators = MoveTemp(Transferred);
		}
	}
	else
	{
		// Ordered graph: UV runs and stamps in stack order. Native: in place. Transfer: each run transferred, then merged.
		int32 Next = 0;
		while (Next < Contributions.Num())
		{
			if (!Contributions[Next].bStamp)
			{
				TArray<CPU::FLayer> Run;
				while (Next < Contributions.Num() && !Contributions[Next].bStamp)
				{
					if (!bMissingTransfer)
					{
						ToCpuLayer(InSurface.Layers[Contributions[Next].Index], Run);
					}
					++Next;
				}
				if (Run.IsEmpty())
				{
					continue;
				}
				if (!Buffers)
				{
					CPU::Accumulate(Accumulators, Run);
					Lap(Local.CompositeMs);
				}
				else
				{
					CPU::FAccumulators Scratch;
					Scratch.Reset(Resolution);
					CPU::Accumulate(Scratch, Run);
					Lap(Local.CompositeMs);
					CPU::FAccumulators Transferred;
					TransferRun(Scratch, Transferred);
					CPU::Merge(Transferred, Accumulators);
					Lap(Local.MergeMs);
				}
				continue;
			}

			const FCharacterTattooBuilderCompositeStamp& Stamp = InSurface.Stamps[Contributions[Next++].Index];
			const FImage* Artwork = Stamp.Opacity > 0.0f ? FindOrReadArtwork(Stamp.Artwork) : nullptr;
			if (!Artwork)
			{
				bArtworkReadFailed |= Stamp.Opacity > 0.0f && Stamp.Artwork != nullptr;
				continue;
			}
			if (Stamps::IsProjectorMode(Stamp))
			{
				const int32 DepthResolution = FMath::Clamp(InStampDepthResolution, 16, 8192);
				TArray<float> Depth;
				RasterStampDepthCached(Stamp, DepthResolution, Depth);
				Lap(Local.StampDepthMs);
				TArray<uint8> Edges;
				CPU::RasterStampProjector(Accumulators, *Stamp.SurfaceGeometry, *Stamp.ConnectedTriangles, Depth, DepthResolution, InStampDepthBias, *Stamp.Projector,
					*Artwork, Stamp.Opacity, Stamp.MinFacing, OutDiagnostics ? &Edges : nullptr, OutDiagnostics ? OutDiagnostics->EdgeTexels : 2);
				if (OutDiagnostics)
				{
					OutDiagnostics->EdgeMask.SetNumZeroed(Resolution * Resolution);
					for (int32 Index = 0; Index < Edges.Num(); ++Index)
					{
						OutDiagnostics->EdgeMask[Index] |= Edges[Index];
					}
				}
			}
			else if (Stamp.Patch)
			{
				CPU::RasterStampPatch(Accumulators, *Stamp.Patch, *Artwork, Stamp.Opacity, Stamp.MinFacing);
			}
			if (OutDiagnostics)
			{
				++OutDiagnostics->StampsDrawn;
			}
			Lap(Local.StampMs);
		}
	}

	if (bArtworkReadFailed)
	{
		TrimArtworkCache();
		return false;
	}

	// Final pad: Transfer surfaces through the dilated target coverage, then the skin mask (skin_baker), if any.
	if (Buffers)
	{
		const TSharedPtr<const TArray<uint32>> TargetIds = FindOrBuildCoverage(Buffers, Resolution, Gutter, /*bSource*/ false, Local.CoverageBuildMs);
		Mark = FPlatformTime::Seconds();
		CPU::FAccumulators Padded;
		CPU::Gather(*TargetIds, Accumulators, Padded);
		Accumulators = MoveTemp(Padded);
		Lap(Local.PadMs);
	}
	if (InSurface.SkinMask && !InSurface.SkinMask->TargetUVs.IsEmpty())
	{
		const TSharedPtr<const TArray<uint32>> MaskIds = FindOrBuildMaskCoverage(InSurface.SkinMask, Resolution, Stamps::GetSkinMaskGutter(InSurface), Local.CoverageBuildMs);
		Mark = FPlatformTime::Seconds();
		CPU::FAccumulators Masked;
		CPU::Gather(*MaskIds, Accumulators, Masked);
		Accumulators = MoveTemp(Masked);
		Lap(Local.MaskMs);
	}

	if (InOutputSize > 0 && InOutputSize != Resolution)
	{
		CPU::FAccumulators Resampled;
		CPU::Resample(Accumulators, InOutputSize, Resampled);
		Accumulators = MoveTemp(Resampled);
	}
	CPU::Resolve(Accumulators, OutMaps);
	Lap(Local.ResolveMs);
	Local.TotalMs = (FPlatformTime::Seconds() - Start) * 1000.0;

	if (InOutTimings)
	{
		auto Add = [](double& InOut, double InValue)
		{
			InOut = FMath::Max(InOut, 0.0) + InValue;
		};
		Add(InOutTimings->CompositeMs, Local.CompositeMs);
		Add(InOutTimings->CoverageBuildMs, Local.CoverageBuildMs);
		Add(InOutTimings->PadMs, Local.PadMs);
		Add(InOutTimings->TransferMs, Local.TransferMs);
		Add(InOutTimings->ResolveMs, Local.ResolveMs);
		Add(InOutTimings->StampMs, Local.StampMs);
		Add(InOutTimings->StampDepthMs, Local.StampDepthMs);
		Add(InOutTimings->MergeMs, Local.MergeMs);
		Add(InOutTimings->MaskMs, Local.MaskMs);
		Add(InOutTimings->TotalMs, Local.TotalMs);
	}
	TrimArtworkCache();
	return true;
}

void FCharacterTattooBuilderCPUCompositor::RasterStampDepthCached(const FCharacterTattooBuilderCompositeStamp& InStamp, int32 InResolution, TArray<float>& OutDepth)
{
	// One depth map per stamp, shared by every surface of the request (the GPU builds it once per graph).
	const FCharacterTattooBuilderStampProjector& Projector = *InStamp.Projector;
	const FCharacterTattooBuilderStampProjector& Cached = LastDepth.Projector;
	if (InStamp.Occluders && LastDepth.Occluders == InStamp.Occluders && LastDepth.Resolution == InResolution && Cached.Center == Projector.Center
		&& Cached.Right == Projector.Right && Cached.Up == Projector.Up && Cached.Normal == Projector.Normal && Cached.SizeCm == Projector.SizeCm)
	{
		OutDepth = LastDepth.Depth;
		return;
	}
	static const TArray<FVector3f> NoOccluders;
	UE::CharacterEditTools::Tattoo::CPU::RasterStampDepth(InResolution, InStamp.Occluders ? TConstArrayView<FVector3f>(InStamp.Occluders->Positions) : TConstArrayView<FVector3f>(NoOccluders),
		Projector, OutDepth);
	LastDepth.Occluders = InStamp.Occluders;
	LastDepth.Projector = Projector;
	LastDepth.Resolution = InResolution;
	LastDepth.Depth = OutDepth;
}

void FCharacterTattooBuilderCPUCompositor::Submit(FCharacterTattooBuilderCompositeRequest&& InRequest, FOnCharacterTattooBuilderCompositeDone InOnDone)
{
	using namespace UE::CharacterEditTools::Tattoo;
	check(IsInGameThread());
	const double SubmitSeconds = FPlatformTime::Seconds();

	Private::FCompositorCompletions::FItem Item;
	Item.Revision = InRequest.Revision;
	Item.SubmitSeconds = SubmitSeconds;
	Item.OnDone = MoveTemp(InOnDone);

	TArray<Private::FCPUUpload> Uploads;
	for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
	{
		Private::FCPUUpload& Upload = Uploads.AddDefaulted_GetRef();
		Upload.Color = Surface.ColorTarget ? Surface.ColorTarget->GameThread_GetRenderTargetResource() : nullptr;
		Upload.Alpha = Surface.AlphaTarget ? Surface.AlphaTarget->GameThread_GetRenderTargetResource() : nullptr;
		// The result is resampled to the targets' size (InteractiveResolution renders smaller than the targets).
		const int32 OutputSize = Surface.ColorTarget ? Surface.ColorTarget->SizeX : 0;
		if (!CompositeSurface(Surface, Upload.Maps, &Item.StageTimings, OutputSize, nullptr, InRequest.StampDepthResolution, InRequest.StampDepthBias))
		{
			Uploads.Pop();
			Item.Stats.bSucceeded = false;
		}
	}
	Item.Stats.GameThreadMs = (FPlatformTime::Seconds() - SubmitSeconds) * 1000.0;
	Item.Stats.GpuMs = -1.0;

	ENQUEUE_RENDER_COMMAND(TattooCompositeCPUUpload)(
		[Uploads = MoveTemp(Uploads), Item = MoveTemp(Item), Completions = Completions](FRHICommandListImmediate& RHICmdList) mutable
		{
			const double Start = FPlatformTime::Seconds();
			for (const Private::FCPUUpload& Upload : Uploads)
			{
				const bool bColor = Private::UploadMap(RHICmdList, Upload.Color, Upload.Maps.Color, Upload.Maps.Resolution);
				const bool bAlpha = Private::UploadMap(RHICmdList, Upload.Alpha, Upload.Maps.Alpha, Upload.Maps.Resolution);
				Item.Stats.bSucceeded &= bColor && bAlpha;
			}
			Item.Stats.RenderThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			Item.StageTimings.UploadMs = Item.Stats.RenderThreadMs;
			Completions->Push(MoveTemp(Item));
		});
}

void FCharacterTattooBuilderCPUCompositor::CancelBefore(int64 InRevision)
{
	Completions->CancelBefore(InRevision);
}

void FCharacterTattooBuilderCPUCompositor::Flush()
{
	check(IsInGameThread());
	FlushRenderingCommands();
	Completions->Drain();
}

const FCharacterTattooBuilderStageTimings& FCharacterTattooBuilderCPUCompositor::GetLastStageTimings() const
{
	return Completions->LastStageTimings;
}

void FCharacterTattooBuilderCPUCompositor::ResetCaches()
{
	ArtworkCache.Reset();
	ArtworkUse = 0;
	CoverageCache.Reset();
	LastDepth = FDepthCache();
}
