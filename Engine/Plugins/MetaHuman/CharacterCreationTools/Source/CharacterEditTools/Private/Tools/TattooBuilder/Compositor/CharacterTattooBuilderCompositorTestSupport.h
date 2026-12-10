// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Engine/Texture2D.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Math/Color.h"
#include "Math/RandomStream.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TextureResource.h"
#include "Containers/StaticArray.h"
#include "Math/Box2D.h"
#include "Templates/Function.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

/** Fixtures of the compositor tests and the benchmarks (UV layers and stamps). Header-only, test builds only. */
namespace UE::CharacterEditTools::Tattoo::CompositorTests
{
	/** A persistent output target as the tool creates it (RGBA16F, UAV, transparent). */
	inline UTextureRenderTarget2D* MakeTarget(int32 InResolution)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Target->RenderTargetFormat = RTF_RGBA16f;
		Target->bCanCreateUAV = true;
		Target->bAutoGenerateMips = false;
		Target->ClearColor = FLinearColor::Transparent;
		Target->AddressX = TA_Clamp;
		Target->AddressY = TA_Clamp;
		Target->InitAutoFormat(InResolution, InResolution);
		Target->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
		return Target;
	}

	/** A Compact8 output target as the tool creates it: colour R8G8B8A8 sRGB without a UAV, coverage R8 (PF_G8) with one. */
	inline UTextureRenderTarget2D* MakeCompactTarget(int32 InResolution, bool bInColor)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Target->bAutoGenerateMips = false;
		Target->ClearColor = FLinearColor::Transparent;
		Target->AddressX = TA_Clamp;
		Target->AddressY = TA_Clamp;
		if (bInColor)
		{
			Target->bCanCreateUAV = false;
			Target->InitCustomFormat(InResolution, InResolution, PF_R8G8B8A8, /*bInForceLinearGamma*/ false);
		}
		else
		{
			Target->RenderTargetFormat = RTF_R8;
			Target->bCanCreateUAV = true;
			Target->InitAutoFormat(InResolution, InResolution);
		}
		Target->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
		return Target;
	}

	/** Colour + alpha targets of one surface, rooted for the test: Float16 (RGBA16F) or, with bInCompact, Compact8. */
	struct FTargets
	{
		TStrongObjectPtr<UTextureRenderTarget2D> Color;
		TStrongObjectPtr<UTextureRenderTarget2D> Alpha;

		explicit FTargets(int32 InResolution, bool bInCompact = false)
			: Color(bInCompact ? MakeCompactTarget(InResolution, true) : MakeTarget(InResolution))
			, Alpha(bInCompact ? MakeCompactTarget(InResolution, false) : MakeTarget(InResolution))
		{
		}
	};

	/**
	 * A transient sRGB BGRA8 texture from InPixels (InSize x InSize, row-major). The platform data feeds the GPU and, in the
	 * editor, the same pixels become the texture source afterwards so the default CPU artwork reader sees them. The source is
	 * set after UpdateResource on purpose: with a source present, UpdateResource starts an async texture build and the GPU
	 * samples the default placeholder texture until it finishes.
	 */
	inline UTexture2D* MakeTexture(const TArray<FColor>& InPixels, int32 InSize)
	{
		check(InPixels.Num() == InSize * InSize);
		UTexture2D* Texture = UTexture2D::CreateTransient(InSize, InSize, PF_B8G8R8A8, NAME_None);
		check(Texture);
		Texture->SRGB = true;
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, InPixels.GetData(), InPixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		Texture->UpdateResource();
#if WITH_EDITORONLY_DATA
		Texture->GetPartial<FTextureBuildData>().Source.Init(InSize, InSize, /*NumSlices*/ 1, /*NumMips*/ 1, TSF_BGRA8, reinterpret_cast<const uint8*>(InPixels.GetData()));
#endif
		return Texture;
	}

	/** Seeded artwork with colour gradients, stripes and a soft alpha blob (exercises bilinear filtering and source alpha). */
	inline TArray<FColor> MakePatternPixels(int32 InSeed, int32 InSize)
	{
		FRandomStream Random(InSeed);
		const FColor A(Random.RandRange(0, 255), Random.RandRange(0, 255), Random.RandRange(0, 255));
		const FColor B(Random.RandRange(0, 255), Random.RandRange(0, 255), Random.RandRange(0, 255));
		const int32 Stripes = Random.RandRange(2, 6);
		const float Softness = Random.FRandRange(0.1f, 0.4f);
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(InSize * InSize);
		for (int32 Y = 0; Y < InSize; ++Y)
		{
			for (int32 X = 0; X < InSize; ++X)
			{
				const float U = (X + 0.5f) / InSize;
				const float V = (Y + 0.5f) / InSize;
				const bool bStripe = (FMath::FloorToInt32(U * Stripes) + FMath::FloorToInt32(V * Stripes)) % 2 == 0;
				const float T = 0.5f + 0.5f * FMath::Sin(6.2831853f * (U + 0.5f * V));
				const FColor& Base = bStripe ? A : B;
				const float R = FMath::Sqrt(FMath::Square(U - 0.5f) + FMath::Square(V - 0.5f)) * 2.0f;
				const float Alpha = FMath::Clamp((1.0f - R) / Softness, 0.0f, 1.0f);
				Pixels[Y * InSize + X] = FColor(
					static_cast<uint8>(FMath::Clamp(Base.R * (0.6f + 0.4f * T), 0.0f, 255.0f)),
					static_cast<uint8>(FMath::Clamp(Base.G * (0.6f + 0.4f * T), 0.0f, 255.0f)),
					static_cast<uint8>(FMath::Clamp(Base.B * (1.0f - 0.4f * T), 0.0f, 255.0f)),
					static_cast<uint8>(FMath::RoundToInt32(Alpha * 255.0f)));
			}
		}
		return Pixels;
	}

	/** The pixels as an sRGB BGRA8 FImage (for the in-memory artwork reader). */
	inline FImage MakeImage(const TArray<FColor>& InPixels, int32 InSize)
	{
		FImage Image(InSize, InSize, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memcpy(Image.RawData.GetData(), InPixels.GetData(), InPixels.Num() * sizeof(FColor));
		return Image;
	}

	inline FCharacterTattooBuilderCompositeLayer MakeCompositeLayer(UTexture* InArtwork, float InOpacity = 1.0f, const FVector2f& InCenter = FVector2f(0.5f, 0.5f),
		const FVector2f& InSize = FVector2f(1.0f, 1.0f), float InRotationDegrees = 0.0f)
	{
		FCharacterTattooBuilderCompositeLayer Layer;
		Layer.Id = FGuid::NewGuid();
		Layer.Artwork = InArtwork;
		Layer.Center = InCenter;
		Layer.Size = InSize;
		Layer.AngleRadians = FMath::DegreesToRadians(InRotationDegrees);
		Layer.Opacity = InOpacity;
		return Layer;
	}

	inline FCharacterTattooBuilderSurfaceRequest MakeSurfaceRequest(FName InSurface, int32 InResolution, TArray<FCharacterTattooBuilderCompositeLayer> InLayers,
		const FTargets& InTargets, TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> InTransfer = nullptr, int32 InGutter = 0)
	{
		FCharacterTattooBuilderSurfaceRequest Surface;
		Surface.Surface = InSurface;
		Surface.Resolution = InResolution;
		Surface.Layers = MoveTemp(InLayers);
		Surface.ColorTarget = InTargets.Color.Get();
		Surface.AlphaTarget = InTargets.Alpha.Get();
		if (InTransfer)
		{
			FCharacterTattooBuilderTransferGeometry Transfer;
			Transfer.Buffers = MoveTemp(InTransfer);
			Transfer.GutterPixels = InGutter;
			Surface.Transfer = MoveTemp(Transfer);
		}
		return Surface;
	}

	/** Submits, flushes and reports whether OnDone ran with the revision. */
	inline bool SubmitAndWait(ICharacterTattooBuilderCompositor& InCompositor, FCharacterTattooBuilderCompositeRequest&& InRequest,
		FCharacterTattooBuilderCompositeStats* OutStats = nullptr)
	{
		const int64 Revision = InRequest.Revision;
		bool bDone = false;
		InCompositor.Submit(MoveTemp(InRequest), FOnCharacterTattooBuilderCompositeDone::CreateLambda(
			[&bDone, OutStats, Revision](int64 InRevision, const FCharacterTattooBuilderCompositeStats& InStats)
			{
				bDone = bDone || InRevision == Revision;
				if (OutStats)
				{
					*OutStats = InStats;
				}
			}));
		InCompositor.Flush();
		return bDone;
	}

	/** Reads a target back as linear floats (flushes rendering). */
	inline bool ReadTarget(UTextureRenderTarget2D* InTarget, TArray<FLinearColor>& OutPixels)
	{
		FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
		OutPixels.Reset();
		return Resource && UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputLinear(Resource, OutPixels) && OutPixels.Num() == InTarget->SizeX * InTarget->SizeY;
	}

	/** -TSBaselineDir=... of tb-build-test.sh (artifacts), or Saved/TattooBuilder. */
	inline FString GetArtifactDir()
	{
		FString Dir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir) || Dir.IsEmpty())
		{
			Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"));
		}
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		return Dir;
	}

	/** Saves |A - B| x InScale as an opaque 8-bit PNG; alpha differences are overlaid in magenta. */
	inline bool SaveDiffPng(const FString& InPath, const TArray<FLinearColor>& InA, const TArray<FLinearColor>& InB, int32 InResolution, float InScale = 16.0f)
	{
		const int64 NumPixels = int64(InResolution) * InResolution;
		if (InResolution <= 0 || InA.Num() != NumPixels || InB.Num() != NumPixels)
		{
			return false;
		}
		FImage Image(InResolution, InResolution, ERawImageFormat::BGRA8, EGammaSpace::Linear);
		const TArrayView64<FColor> Pixels = Image.AsBGRA8();
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			const FLinearColor Delta = InA[Index] - InB[Index];
			const FLinearColor D(FMath::Abs(Delta.R) * InScale, FMath::Abs(Delta.G) * InScale, FMath::Abs(Delta.B) * InScale, FMath::Abs(Delta.A) * InScale);
			const float AlphaDiff = FMath::Clamp(D.A * 255.0f, 0.0f, 255.0f);
			Pixels[Index] = FColor(
				static_cast<uint8>(FMath::Max(FMath::Clamp(D.R * 255.0f, 0.0f, 255.0f), AlphaDiff)),
				static_cast<uint8>(FMath::Clamp(D.G * 255.0f, 0.0f, 255.0f)),
				static_cast<uint8>(FMath::Max(FMath::Clamp(D.B * 255.0f, 0.0f, 255.0f), AlphaDiff)),
				255);
		}
		return FImageUtils::SaveImageByExtension(*InPath, Image);
	}

	/** Per-channel mean abs error and the fraction of pixels whose max channel diff is <= InMaxDiff. */
	struct FDiffStats
	{
		double MeanAbs[4] = { 0.0, 0.0, 0.0, 0.0 };
		double MaxAbs = 0.0;
		double FractionWithinMax = 1.0;
		int64 NumPixels = 0;
	};

	inline FDiffStats CompareImages(const TArray<FLinearColor>& InA, const TArray<FLinearColor>& InB, float InMaxDiff)
	{
		FDiffStats Stats;
		const int64 Num = FMath::Min(InA.Num(), InB.Num());
		Stats.NumPixels = Num;
		if (Num == 0 || InA.Num() != InB.Num())
		{
			Stats.MaxAbs = TNumericLimits<double>::Max();
			Stats.FractionWithinMax = 0.0;
			return Stats;
		}
		int64 Within = 0;
		for (int64 Index = 0; Index < Num; ++Index)
		{
			const FLinearColor& A = InA[Index];
			const FLinearColor& B = InB[Index];
			const double D[4] = { FMath::Abs(A.R - B.R), FMath::Abs(A.G - B.G), FMath::Abs(A.B - B.B), FMath::Abs(A.A - B.A) };
			double PixelMax = 0.0;
			for (int32 Channel = 0; Channel < 4; ++Channel)
			{
				Stats.MeanAbs[Channel] += D[Channel];
				PixelMax = FMath::IsFinite(D[Channel]) ? FMath::Max(PixelMax, D[Channel]) : TNumericLimits<double>::Max();
			}
			Stats.MaxAbs = FMath::Max(Stats.MaxAbs, PixelMax);
			Within += PixelMax <= InMaxDiff ? 1 : 0;
		}
		for (double& Mean : Stats.MeanAbs)
		{
			Mean /= Num;
		}
		Stats.FractionWithinMax = static_cast<double>(Within) / Num;
		return Stats;
	}

	/** Prototype quad(): two triangles (x0,y0)(x1,y0)(x1,y1) and (x0,y0)(x1,y1)(x0,y1). */
	inline void AppendQuad(TArray<FVector2f>& OutCorners, float InX0, float InY0, float InX1, float InY1)
	{
		OutCorners.Append({ FVector2f(InX0, InY0), FVector2f(InX1, InY0), FVector2f(InX1, InY1), FVector2f(InX0, InY0), FVector2f(InX1, InY1), FVector2f(InX0, InY1) });
	}

	/** Synthetic skin mesh of the stamp tests: positions (cm), unit normals, UV0 and 3 indices per triangle. */
	struct FTestMesh
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector2f> UVs;
		TArray<int32> Indices;

		int32 NumTriangles() const
		{
			return Indices.Num() / 3;
		}

		/** All triangles as a reference-space position list (3 per triangle), appended to OutPositions (occluders). */
		void AppendTrianglePositions(TArray<FVector3f>& OutPositions) const
		{
			for (const int32 Index : Indices)
			{
				OutPositions.Add(Positions[Index]);
			}
		}

		TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> MakeGeometry(const FString& InKey) const
		{
			return FCharacterTattooBuilderStampSurfaceGeometry::Create(InKey, Positions, Normals, UVs, Indices);
		}

		TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> MakeSkinMask(const FString& InKey, int32 InGutter = -1) const
		{
			TSharedPtr<FCharacterTattooBuilderSkinMaskGeometry> Mask = MakeShared<FCharacterTattooBuilderSkinMaskGeometry>();
			Mask->Key = InKey;
			Mask->GutterPixels = InGutter;
			for (const int32 Index : Indices)
			{
				Mask->TargetUVs.Add(UVs[Index]);
			}
			return Mask;
		}
	};

	/**
	 * A (CellsX x CellsY) grid over the parameter square [0,1]^2: InSurfaceFunction(S, T, OutPosition, OutNormal) gives the reference
	 * position and normal, UV0 maps (S, T) linearly onto [InUVMin, InUVMax] (V down = T).
	 */
	inline FTestMesh MakeParametricMesh(int32 InCellsX, int32 InCellsY, TFunctionRef<void(float, float, FVector3f&, FVector3f&)> InSurfaceFunction,
		const FVector2f& InUVMin, const FVector2f& InUVMax)
	{
		check(InCellsX > 0 && InCellsY > 0);
		FTestMesh Mesh;
		for (int32 J = 0; J <= InCellsY; ++J)
		{
			for (int32 I = 0; I <= InCellsX; ++I)
			{
				const float S = static_cast<float>(I) / InCellsX;
				const float T = static_cast<float>(J) / InCellsY;
				FVector3f P;
				FVector3f N;
				InSurfaceFunction(S, T, P, N);
				Mesh.Positions.Add(P);
				Mesh.Normals.Add(N.GetSafeNormal());
				Mesh.UVs.Add(FVector2f(FMath::Lerp(InUVMin.X, InUVMax.X, S), FMath::Lerp(InUVMin.Y, InUVMax.Y, T)));
			}
		}
		for (int32 J = 0; J < InCellsY; ++J)
		{
			for (int32 I = 0; I < InCellsX; ++I)
			{
				const int32 V00 = J * (InCellsX + 1) + I;
				const int32 V10 = V00 + 1;
				const int32 V01 = V00 + InCellsX + 1;
				const int32 V11 = V01 + 1;
				Mesh.Indices.Append({ V00, V10, V11, V00, V11, V01 });
			}
		}
		return Mesh;
	}

	/** Flat sheet in the plane Z = InZ (normal +Z) over [InMin, InMax] in XY, Y up = V up (T runs from +Y to -Y). */
	inline FTestMesh MakeFlatMesh(const FVector2f& InMin, const FVector2f& InMax, float InZ, int32 InCells, const FVector2f& InUVMin, const FVector2f& InUVMax)
	{
		return MakeParametricMesh(InCells, InCells, [&](float InS, float InT, FVector3f& OutP, FVector3f& OutN)
		{
			OutP = FVector3f(FMath::Lerp(InMin.X, InMax.X, InS), FMath::Lerp(InMax.Y, InMin.Y, InT), InZ);
			OutN = FVector3f(0.0f, 0.0f, 1.0f);
		}, InUVMin, InUVMax);
	}

	/** Projector looking down -InNormal at InCenter (project_steps frame; right = InRight rotated by InRotationDegrees CCW). */
	inline FCharacterTattooBuilderStampProjector MakeProjector(const FVector3f& InCenter, const FVector3f& InNormal, const FVector3f& InRight, const FVector2f& InSizeCm,
		float InDepthCm, float InMinFacing = 0.25f, float InRotationDegrees = 0.0f)
	{
		const FVector3f N = InNormal.GetSafeNormal();
		const FVector3f R0 = (InRight - N * FVector3f::DotProduct(InRight, N)).GetSafeNormal();
		const FVector3f U0 = FVector3f::CrossProduct(N, R0);
		const float C = FMath::Cos(FMath::DegreesToRadians(InRotationDegrees));
		const float S = FMath::Sin(FMath::DegreesToRadians(InRotationDegrees));
		FCharacterTattooBuilderStampProjector Projector;
		Projector.Center = InCenter;
		Projector.Normal = N;
		Projector.Right = R0 * C + U0 * S;
		Projector.Up = R0 * -S + U0 * C;
		Projector.SizeCm = FVector3f(InSizeCm.X, InSizeCm.Y, InDepthCm);
		Projector.MinFacing = InMinFacing;
		return Projector;
	}

	/** Axis-aligned region of projector (u, v) space hidden by a nearer occluder (analytic test reference). */
	struct FProjectorRect
	{
		FVector2f Min = FVector2f::ZeroVector;
		FVector2f Max = FVector2f::ZeroVector;
	};

	/**
	 * Test reference patch of an unoccluded (or rectangle-occluded) mesh: the triangles InTriangles (all when empty) clipped in
	 * projector space by u, v in [0, 1], depth in [-1, 1], facing in [MinFacing, 1.000001] (project_steps _clip), minus InHidden,
	 * fanned into triangles with area > 1e-14 in projector and UV space. Exact for scenes without other occlusion.
	 */
	inline TSharedPtr<FCharacterTattooBuilderStampPatch> ClipToProjector(const FTestMesh& InMesh, const FCharacterTattooBuilderStampProjector& InProjector,
		TConstArrayView<int32> InTriangles = {}, TConstArrayView<FProjectorRect> InHidden = {})
	{
		using FVertex = TStaticArray<double, 6>;  // u, v, depth, facing, U, V
		using FPolygon = TArray<FVertex, TInlineAllocator<12>>;
		auto Clip = [](const FPolygon& InPolygon, int32 InAxis, double InLimit, bool bInKeepAbove)
		{
			FPolygon Out;
			const int32 Num = InPolygon.Num();
			for (int32 Index = 0; Index < Num; ++Index)
			{
				const FVertex& A = InPolygon[Index];
				const FVertex& B = InPolygon[(Index + 1) % Num];
				const double DA = bInKeepAbove ? A[InAxis] - InLimit : InLimit - A[InAxis];
				const double DB = bInKeepAbove ? B[InAxis] - InLimit : InLimit - B[InAxis];
				if (DA >= 0.0)
				{
					Out.Add(A);
				}
				if ((DA >= 0.0) != (DB >= 0.0))
				{
					const double T = DA / (DA - DB);
					FVertex V;
					for (int32 C = 0; C < 6; ++C)
					{
						V[C] = A[C] + (B[C] - A[C]) * T;
					}
					Out.Add(V);
				}
			}
			return Out;
		};
		const double W = InProjector.SizeCm.X;
		const double H = InProjector.SizeCm.Y;
		const double D = InProjector.SizeCm.Z;
		TSharedPtr<FCharacterTattooBuilderStampPatch> Patch = MakeShared<FCharacterTattooBuilderStampPatch>();
		auto Emit = [&Patch](const FPolygon& InPolygon)
		{
			for (int32 Index = 1; Index + 1 < InPolygon.Num(); ++Index)
			{
				const FVertex* Corners[3] = { &InPolygon[0], &InPolygon[Index], &InPolygon[Index + 1] };
				auto Area = [&Corners](int32 InX, int32 InY)
				{
					return 0.5 * FMath::Abs(((*Corners[1])[InX] - (*Corners[0])[InX]) * ((*Corners[2])[InY] - (*Corners[0])[InY])
						- ((*Corners[2])[InX] - (*Corners[0])[InX]) * ((*Corners[1])[InY] - (*Corners[0])[InY]));
				};
				if (Area(0, 1) <= 1e-14 || Area(4, 5) <= 1e-14)
				{
					continue;
				}
				for (const FVertex* V : Corners)
				{
					Patch->ProjectorCorners.Add(FVector4f((*V)[0], (*V)[1], (*V)[2], (*V)[3]));
					Patch->TargetUVs.Add(FVector2f((*V)[4], (*V)[5]));
				}
			}
		};
		const int32 NumListed = InTriangles.IsEmpty() ? InMesh.NumTriangles() : InTriangles.Num();
		for (int32 Listed = 0; Listed < NumListed; ++Listed)
		{
			const int32 Triangle = InTriangles.IsEmpty() ? Listed : InTriangles[Listed];
			if (Triangle < 0 || Triangle >= InMesh.NumTriangles())
			{
				continue;
			}
			FPolygon Polygon;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vertex = InMesh.Indices[Triangle * 3 + Corner];
				const FVector3d P = FVector3d(InMesh.Positions[Vertex] - InProjector.Center);
				FVertex V;
				V[0] = 0.5 + P.Dot(FVector3d(InProjector.Right)) / W;
				V[1] = 0.5 - P.Dot(FVector3d(InProjector.Up)) / H;
				V[2] = P.Dot(FVector3d(InProjector.Normal)) / D;
				V[3] = FVector3d(InMesh.Normals[Vertex]).Dot(FVector3d(InProjector.Normal));
				V[4] = InMesh.UVs[Vertex].X;
				V[5] = InMesh.UVs[Vertex].Y;
				Polygon.Add(V);
			}
			Polygon = Clip(Polygon, 0, 0.0, true);
			Polygon = Clip(Polygon, 0, 1.0, false);
			Polygon = Clip(Polygon, 1, 0.0, true);
			Polygon = Clip(Polygon, 1, 1.0, false);
			Polygon = Clip(Polygon, 2, -1.0, true);
			Polygon = Clip(Polygon, 2, 1.0, false);
			Polygon = Clip(Polygon, 3, InProjector.MinFacing, true);
			Polygon = Clip(Polygon, 3, 1.000001, false);
			if (Polygon.Num() < 3)
			{
				continue;
			}
			TArray<FPolygon> Pieces = { Polygon };
			for (const FProjectorRect& Rect : InHidden)
			{
				TArray<FPolygon> Next;
				for (const FPolygon& Piece : Pieces)
				{
					Next.Add(Clip(Piece, 0, Rect.Min.X, false));
					const FPolygon Right = Clip(Piece, 0, Rect.Min.X, true);
					Next.Add(Clip(Right, 0, Rect.Max.X, true));
					const FPolygon Middle = Clip(Right, 0, Rect.Max.X, false);
					Next.Add(Clip(Middle, 1, Rect.Min.Y, false));
					Next.Add(Clip(Middle, 1, Rect.Max.Y, true));
				}
				Pieces = MoveTemp(Next);
			}
			for (const FPolygon& Piece : Pieces)
			{
				if (Piece.Num() >= 3)
				{
					Emit(Piece);
				}
			}
		}
		return Patch;
	}

	/** Triangles of InMesh with at least one corner inside the projector footprint (u, v in [0, 1] with a margin): the connected list of convex sheets. */
	inline TArray<int32> FindTrianglesInFootprint(const FTestMesh& InMesh, const FCharacterTattooBuilderStampProjector& InProjector, float InMargin = 0.05f)
	{
		TArray<int32> Triangles;
		for (int32 Triangle = 0; Triangle < InMesh.NumTriangles(); ++Triangle)
		{
			FBox2f Bounds(ForceInit);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector3f P = InMesh.Positions[InMesh.Indices[Triangle * 3 + Corner]] - InProjector.Center;
				Bounds += FVector2f(0.5f + FVector3f::DotProduct(P, InProjector.Right) / InProjector.SizeCm.X, 0.5f - FVector3f::DotProduct(P, InProjector.Up) / InProjector.SizeCm.Y);
			}
			if (Bounds.Max.X >= -InMargin && Bounds.Min.X <= 1.0f + InMargin && Bounds.Max.Y >= -InMargin && Bounds.Min.Y <= 1.0f + InMargin)
			{
				Triangles.Add(Triangle);
			}
		}
		return Triangles;
	}

	/** A "CPU"-mode stamp contribution. */
	inline FCharacterTattooBuilderCompositeStamp MakePatchStamp(UTexture* InArtwork, TSharedPtr<const FCharacterTattooBuilderStampPatch> InPatch, float InOpacity, float InMinFacing,
		int32 InStackIndex)
	{
		FCharacterTattooBuilderCompositeStamp Stamp;
		Stamp.Id = FGuid::NewGuid();
		Stamp.StackIndex = InStackIndex;
		Stamp.Artwork = InArtwork;
		Stamp.Opacity = InOpacity;
		Stamp.MinFacing = InMinFacing;
		Stamp.Patch = MoveTemp(InPatch);
		return Stamp;
	}

	/** A "GPU"-mode stamp contribution. */
	inline FCharacterTattooBuilderCompositeStamp MakeProjectorStamp(UTexture* InArtwork, const FCharacterTattooBuilderStampProjector& InProjector,
		TArray<int32> InConnected, TSharedPtr<const FCharacterTattooBuilderStampOccluders> InOccluders, TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> InGeometry,
		float InOpacity, int32 InStackIndex)
	{
		FCharacterTattooBuilderCompositeStamp Stamp;
		Stamp.Id = FGuid::NewGuid();
		Stamp.StackIndex = InStackIndex;
		Stamp.Artwork = InArtwork;
		Stamp.Opacity = InOpacity;
		Stamp.MinFacing = InProjector.MinFacing;
		Stamp.Projector = InProjector;
		Stamp.ConnectedTriangles = MakeShared<TArray<int32>>(MoveTemp(InConnected));
		Stamp.Occluders = MoveTemp(InOccluders);
		Stamp.SurfaceGeometry = MoveTemp(InGeometry);
		return Stamp;
	}

	/** Reads a whole request back: CPU backend through CompositeSurface (works on the null RHI too), GPU through its targets. */
	inline bool CompositeAndRead(ICharacterTattooBuilderCompositor& InCompositor, FCharacterTattooBuilderCompositeRequest&& InRequest, TArray<TArray<FLinearColor>>& OutColor,
		TArray<TArray<FLinearColor>>& OutAlpha)
	{
		OutColor.Reset();
		OutAlpha.Reset();
		if (InCompositor.GetBackend() == ECharacterTattooBuilderBackend::CPU)
		{
			FCharacterTattooBuilderCPUCompositor& Cpu = static_cast<FCharacterTattooBuilderCPUCompositor&>(InCompositor);
			for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
			{
				UE::CharacterEditTools::Tattoo::CPU::FMaps Maps;
				if (!Cpu.CompositeSurface(Surface, Maps, nullptr, Surface.ColorTarget ? Surface.ColorTarget->SizeX : 0, nullptr, InRequest.StampDepthResolution, InRequest.StampDepthBias))
				{
					return false;
				}
				OutColor.Add(MoveTemp(Maps.Color));
				OutAlpha.Add(MoveTemp(Maps.Alpha));
			}
			return true;
		}
		TArray<UTextureRenderTarget2D*> Colors;
		TArray<UTextureRenderTarget2D*> Alphas;
		for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
		{
			Colors.Add(Surface.ColorTarget);
			Alphas.Add(Surface.AlphaTarget);
		}
		FCharacterTattooBuilderCompositeStats Stats;
		if (!SubmitAndWait(InCompositor, MoveTemp(InRequest), &Stats) || !Stats.bSucceeded)
		{
			return false;
		}
		for (int32 Index = 0; Index < Colors.Num(); ++Index)
		{
			if (!ReadTarget(Colors[Index], OutColor.AddDefaulted_GetRef()) || !ReadTarget(Alphas[Index], OutAlpha.AddDefaulted_GetRef()))
			{
				return false;
			}
		}
		return true;
	}

	/** Colour with alpha replaced by the Alpha map's (the shading inputs: rgb + coverage), for comparisons. */
	inline TArray<FLinearColor> CombineColorAlpha(const TArray<FLinearColor>& InColor, const TArray<FLinearColor>& InAlpha)
	{
		TArray<FLinearColor> Out = InColor;
		for (int32 Index = 0; Index < Out.Num() && Index < InAlpha.Num(); ++Index)
		{
			Out[Index].A = InAlpha[Index].R;
		}
		return Out;
	}

	/** Like CompareImages, but pixels where InExclude is non-zero don't count for the within-InMaxDiff fraction (edge allowance). */
	inline FDiffStats CompareImagesExcluding(const TArray<FLinearColor>& InA, const TArray<FLinearColor>& InB, float InMaxDiff, const TArray<uint8>& InExclude)
	{
		FDiffStats Stats = CompareImages(InA, InB, InMaxDiff);
		const int64 Num = FMath::Min(InA.Num(), InB.Num());
		if (Num == 0 || InA.Num() != InB.Num())
		{
			Stats.FractionWithinMax = 0.0;
			return Stats;
		}
		int64 Counted = 0;
		int64 Within = 0;
		for (int64 Index = 0; Index < Num; ++Index)
		{
			if (InExclude.IsValidIndex(Index) && InExclude[Index])
			{
				continue;
			}
			const FLinearColor& A = InA[Index];
			const FLinearColor& B = InB[Index];
			const double Differences[4] = { FMath::Abs(A.R - B.R), FMath::Abs(A.G - B.G), FMath::Abs(A.B - B.B), FMath::Abs(A.A - B.A) };
			double PixelMax = 0.0;
			for (const double Difference : Differences)
			{
				PixelMax = FMath::IsFinite(Difference) ? FMath::Max(PixelMax, Difference) : TNumericLimits<double>::Max();
			}
			++Counted;
			Within += PixelMax <= InMaxDiff ? 1 : 0;
		}
		Stats.FractionWithinMax = Counted > 0 ? static_cast<double>(Within) / Counted : 0.0;
		return Stats;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
