// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Math/RandomStream.h"
#include "RenderingThread.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Fixtures of the GPU compositor internals tests (dirty-rect recomposite, fused resolve, coverage residency) and of the
 * Benchmark.Internals test: synthetic surfaces, a seeded layer stack, the edit sequence and an image comparison.
 */
namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	inline const TCHAR* const DirtyRectCVar = TEXT("CharacterEditTools.TattooBuilder.DirtyRect");
	inline const TCHAR* const FuseResolveCVar = TEXT("CharacterEditTools.TattooBuilder.FuseResolve");

	inline int32 GetCVarInt(const TCHAR* InName)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName);
		return Variable ? Variable->GetInt() : -1;
	}

	inline uint32 GetCVarSetByFlags(const TCHAR* InName)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName);
		return Variable ? Variable->GetFlags() & ECVF_SetByMask : 0;
	}

	inline void RestoreCVarInt(const TCHAR* InName, int32 InValue, uint32 InSetByFlags)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName))
		{
			Variable->ClearFlags(ECVF_SetByMask);
			Variable->Set(InValue, static_cast<EConsoleVariableFlags>(InSetByFlags));
		}
		FlushRenderingCommands();
	}

	/**
	 * Sets an int console variable and flushes, so the render thread sees it before the next submit. Sets at the variable's current
	 * priority (at least SetByCode), so a test also overrides a kill switch set from the console or -ExecCmds (SetByConsole).
	 */
	inline void SetCVarInt(const TCHAR* InName, int32 InValue)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName))
		{
			Variable->SetWithCurrentPriority(InValue, NAME_None, /*MaxPriority*/ ECVF_SetByConsole, /*MinPriority*/ ECVF_SetByCode);
		}
		FlushRenderingCommands();
	}

	/** Restores the dirty-rect and fuse console variables at the end of a scope. */
	struct FScopedCompositorCVars
	{
		const int32 PreviousDirty = GetCVarInt(DirtyRectCVar);
		const int32 PreviousFuse = GetCVarInt(FuseResolveCVar);
		const uint32 PreviousDirtyFlags = GetCVarSetByFlags(DirtyRectCVar);
		const uint32 PreviousFuseFlags = GetCVarSetByFlags(FuseResolveCVar);

		~FScopedCompositorCVars()
		{
			RestoreCVarInt(DirtyRectCVar, PreviousDirty, PreviousDirtyFlags);
			RestoreCVarInt(FuseResolveCVar, PreviousFuse, PreviousFuseFlags);
		}

		void Set(int32 InDirtyRect, int32 InFuse) const
		{
			SetCVarInt(DirtyRectCVar, InDirtyRect);
			SetCVarInt(FuseResolveCVar, InFuse);
		}
	};

	/** Face skin mask: a 32x32 grid of quads with every 4th cell missing (holes, so the mask pad matters). */
	inline TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> MakeHoleyMask()
	{
		TSharedPtr<FCharacterTattooBuilderSkinMaskGeometry> Mask = MakeShared<FCharacterTattooBuilderSkinMaskGeometry>();
		Mask->Key = TEXT("TattooTestHoleyMask");
		constexpr int32 Cells = 32;
		for (int32 Y = 0; Y < Cells; ++Y)
		{
			for (int32 X = 0; X < Cells; ++X)
			{
				if ((X * 7 + Y * 3) % 4 == 0)
				{
					continue;
				}
				const float X0 = static_cast<float>(X) / Cells;
				const float Y0 = static_cast<float>(Y) / Cells;
				const float X1 = (X + 0.85f) / Cells;
				const float Y1 = (Y + 0.85f) / Cells;
				Mask->TargetUVs.Append({ FVector2f(X0, Y0), FVector2f(X1, Y0), FVector2f(X1, Y1), FVector2f(X0, Y0), FVector2f(X1, Y1), FVector2f(X0, Y1) });
			}
		}
		return Mask;
	}

	/** The synthetic body-like transfer of the composite benchmark (16 islands of 40x40 quads, permuted, warped). */
	inline TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> MakeBodyLikeTransfer()
	{
		constexpr int32 IslandsPerSide = 4;
		constexpr int32 QuadsPerIsland = 40;
		constexpr float Gap = 0.01f;
		const int32 Slots[IslandsPerSide * IslandsPerSide] = { 5, 12, 0, 9, 14, 3, 7, 10, 1, 15, 6, 11, 2, 8, 13, 4 };
		TArray<FVector2f> Source;
		TArray<FVector2f> Target;
		const float Cell = 1.0f / IslandsPerSide;
		for (int32 Island = 0; Island < IslandsPerSide * IslandsPerSide; ++Island)
		{
			const FVector2f SourceMin(Cell * (Island % IslandsPerSide) + Gap, Cell * (Island / IslandsPerSide) + Gap);
			const FVector2f TargetMin(Cell * (Slots[Island] % IslandsPerSide) + Gap, Cell * (Slots[Island] / IslandsPerSide) + Gap);
			const float SourceSpan = Cell - 2.0f * Gap;
			const float TargetSpan = (Cell - 2.0f * Gap) * 0.9f;
			auto SourceAt = [&](int32 InI, int32 InJ)
			{
				return SourceMin + FVector2f(InI, InJ) * (SourceSpan / QuadsPerIsland);
			};
			auto TargetAt = [&](int32 InI, int32 InJ)
			{
				const FVector2f T(static_cast<float>(InI) / QuadsPerIsland, static_cast<float>(InJ) / QuadsPerIsland);
				const FVector2f Warp(0.02f * FMath::Sin(6.2831853f * T.Y), 0.02f * FMath::Sin(6.2831853f * T.X));
				return TargetMin + (T * 0.96f + FVector2f(0.02f, 0.02f) + Warp * T * (FVector2f(1.0f, 1.0f) - T)) * TargetSpan;
			};
			for (int32 J = 0; J < QuadsPerIsland; ++J)
			{
				for (int32 I = 0; I < QuadsPerIsland; ++I)
				{
					const int32 Corners[6][2] = { { I, J }, { I + 1, J }, { I + 1, J + 1 }, { I, J }, { I + 1, J + 1 }, { I, J + 1 } };
					for (const int32* Corner : Corners)
					{
						Source.Add(SourceAt(Corner[0], Corner[1]));
						Target.Add(TargetAt(Corner[0], Corner[1]));
					}
				}
			}
		}
		return FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("TattooTestBodyLike"), MoveTemp(Source), MoveTemp(Target));
	}

	struct FSurfaceCase
	{
		FString Name;
		TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer;
		TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask;
	};

	/** Face, Face + holey skin mask, and the synthetic Body transfer. */
	inline TArray<FSurfaceCase> MakeSurfaceCases()
	{
		TArray<FSurfaceCase> Surfaces;
		Surfaces.Add({ TEXT("Face"), nullptr, nullptr });
		Surfaces.Add({ TEXT("FaceMask"), nullptr, MakeHoleyMask() });
		Surfaces.Add({ TEXT("Body"), MakeBodyLikeTransfer(), nullptr });
		return Surfaces;
	}

	inline FCharacterTattooBuilderSurfaceRequest MakeCaseSurface(const FSurfaceCase& InCase, int32 InResolution, const TArray<FCharacterTattooBuilderCompositeLayer>& InLayers,
		const FTargets& InTargets, uint64 InTargetGeneration = 0)
	{
		const int32 Gutter = FMath::Clamp(InResolution / 256, 0, 16);
		FCharacterTattooBuilderSurfaceRequest Surface = MakeSurfaceRequest(*InCase.Name, InResolution, InLayers, InTargets, InCase.Transfer, Gutter);
		Surface.SkinMask = InCase.Mask;
		Surface.TargetGeneration = InTargetGeneration;
		return Surface;
	}

	/** InCount seeded 512 px pattern textures. */
	inline TArray<TStrongObjectPtr<UTexture2D>> MakeArtworks(int32 InCount = 8, int32 InSeed = 900)
	{
		constexpr int32 ArtworkSize = 512;
		TArray<TStrongObjectPtr<UTexture2D>> Artworks;
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			Artworks.Emplace(MakeTexture(MakePatternPixels(InSeed + Index, ArtworkSize), ArtworkSize));
		}
		FlushRenderingCommands();
		return Artworks;
	}

	/** InNumLayers seeded layers over InArtworks (the same stack for the same count). */
	inline TArray<FCharacterTattooBuilderCompositeLayer> MakeSeededLayers(const TArray<TStrongObjectPtr<UTexture2D>>& InArtworks, int32 InNumLayers)
	{
		FRandomStream Random(4900 + InNumLayers);
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		for (int32 Index = 0; Index < InNumLayers; ++Index)
		{
			Layers.Add(MakeCompositeLayer(InArtworks[Random.RandRange(0, InArtworks.Num() - 1)].Get(), Random.FRandRange(0.4f, 1.0f),
				FVector2f(Random.FRandRange(0.15f, 0.85f), Random.FRandRange(0.15f, 0.85f)),
				FVector2f(Random.FRandRange(0.08f, 0.25f), Random.FRandRange(0.08f, 0.25f)), Random.FRandRange(-180.0f, 180.0f)));
		}
		return Layers;
	}

	struct FEdit
	{
		const TCHAR* Name;
		TFunction<void(TArray<FCharacterTattooBuilderCompositeLayer>&)> Apply;
	};

	/** The edit sequence over a 12-layer stack: move, rotate, scale, opacity, artwork swap, reorder, insert, remove, move to a corner, no-op. */
	inline TArray<FEdit> MakeEditSequence(const TArray<TStrongObjectPtr<UTexture2D>>& InArtworks)
	{
		check(InArtworks.Num() >= 8);
		UTexture2D* const Swap6 = InArtworks[6].Get();
		UTexture2D* const Swap7 = InArtworks[7].Get();
		UTexture2D* const Inserted = InArtworks[1].Get();
		TArray<FEdit> Edits;
		Edits.Add({ TEXT("move"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[3].Center += FVector2f(0.03f, -0.02f); } });
		Edits.Add({ TEXT("rotate"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[5].AngleRadians += 0.4f; } });
		Edits.Add({ TEXT("scale"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[7].Size *= 1.3f; } });
		Edits.Add({ TEXT("opacity"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[2].Opacity = 0.2f; } });
		Edits.Add({ TEXT("artwork"), [Swap6, Swap7](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[4].Artwork = InOut[4].Artwork == Swap7 ? Swap6 : Swap7; } });
		Edits.Add({ TEXT("reorder"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut.Swap(1, 9); } });
		Edits.Add({ TEXT("add"), [Inserted](TArray<FCharacterTattooBuilderCompositeLayer>& InOut)
			{
				InOut.Insert(MakeCompositeLayer(Inserted, 0.9f, FVector2f(0.3f, 0.6f), FVector2f(0.2f, 0.15f), 30.0f), 6);
			} });
		Edits.Add({ TEXT("remove"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut.RemoveAt(0); } });
		Edits.Add({ TEXT("move_to_edge"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) { InOut[0].Center = FVector2f(0.98f, 0.02f); } });
		Edits.Add({ TEXT("noop"), [](TArray<FCharacterTattooBuilderCompositeLayer>& InOut) {} });
		return Edits;
	}

	struct FPixelDiff
	{
		float MaxAbs = 0.0f;
		int64 Over = 0;
	};

	/** Max |A - B| over RGBA and the number of pixels above InTolerance (1e9 when no valid comparison is possible). */
	inline FPixelDiff ComparePixels(const TArray<FLinearColor>& InA, const TArray<FLinearColor>& InB, float InTolerance = 1e-3f)
	{
		FPixelDiff Out;
		if (InA.IsEmpty() || InA.Num() != InB.Num())
		{
			Out.MaxAbs = 1e9f;
			return Out;
		}
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			const FLinearColor& A = InA[Index];
			const FLinearColor& B = InB[Index];
			const float Channels[] = { A.R - B.R, A.G - B.G, A.B - B.B, A.A - B.A };
			float Diff = 0.0f;
			bool bFinite = true;
			for (const float Channel : Channels)
			{
				bFinite &= FMath::IsFinite(Channel);
				Diff = FMath::Max(Diff, FMath::Abs(Channel));
			}
			if (!bFinite)
			{
				Out.MaxAbs = 1e9f;
				++Out.Over;
				continue;
			}
			Out.MaxAbs = FMath::Max(Out.MaxAbs, Diff);
			Out.Over += Diff > InTolerance ? 1 : 0;
		}
		return Out;
	}

	/** ComparePixels over the Color and the Alpha target of two target pairs. */
	inline FPixelDiff CompareTargets(const FTargets& InA, const FTargets& InB, float InTolerance = 1e-3f)
	{
		TArray<FLinearColor> ColorA;
		TArray<FLinearColor> AlphaA;
		TArray<FLinearColor> ColorB;
		TArray<FLinearColor> AlphaB;
		if (!ReadTarget(InA.Color.Get(), ColorA) || !ReadTarget(InA.Alpha.Get(), AlphaA)
			|| !ReadTarget(InB.Color.Get(), ColorB) || !ReadTarget(InB.Alpha.Get(), AlphaB))
		{
			return { 1e9f, 0 };
		}
		const FPixelDiff Color = ComparePixels(ColorA, ColorB, InTolerance);
		const FPixelDiff Alpha = ComparePixels(AlphaA, AlphaB, InTolerance);
		return { FMath::Max(Color.MaxAbs, Alpha.MaxAbs), Color.Over + Alpha.Over };
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
