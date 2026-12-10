// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

// Benchmark of the live output target layouts, at the compositor level: Float16 (2 x RGBA16F RT with UAVs), B16R8 (RGBA16F colour +
// R8 coverage) and Compact8 (R8G8B8A8 sRGB colour without a UAV, resolved through a UNORM transient + copy, + R8 coverage with a UAV),
// for a UV-layer drag and a stamp drag on Face and a synthetic body-like transfer at 2K and 4K. Per layout: per-update times
// (GT, RT, GPU, the resolve stage), target memory, render-target pool growth over the drag samples, and difference to Float16.
// Writes output_targets.csv to the artifact dir.

#include "Algo/Sort.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "RenderGraphResources.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditTools::Tattoo::OutputTargetsBenchmark
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	enum class EMode : uint8 { A, B16R8, B8R8 };
	static const TCHAR* ModeName(EMode InMode)
	{
		switch (InMode)
		{
		case EMode::A: return TEXT("Float16_2xRGBA16F_RT");
		case EMode::B16R8: return TEXT("B16R8_RGBA16F_RT+R8_RT");
		case EMode::B8R8: return TEXT("Compact8_RGBA8sRGB_RT+R8_RT");
		}
		return TEXT("?");
	}

	static double Median(TArray<double> In)
	{
		if (In.IsEmpty())
		{
			return -1.0;
		}
		Algo::Sort(In);
		return (In.Num() % 2) ? In[In.Num() / 2] : 0.5 * (In[In.Num() / 2 - 1] + In[In.Num() / 2]);
	}
	static double P95(TArray<double> In)
	{
		if (In.IsEmpty())
		{
			return -1.0;
		}
		Algo::Sort(In);
		return In[FMath::Clamp(FMath::CeilToInt32(0.95 * In.Num()) - 1, 0, In.Num() - 1)];
	}

	/** Live GPU texture + render target memory (MiB) from the RHI; render thread flushed first. */
	static double QueryGpuTextureMiB()
	{
		return UE::CharacterEditTools::Tattoo::Tests::FMemorySample::Take().GpuTextures / (1024.0 * 1024.0);
	}

	/** InFormat, or with bInRGBA8SRGB the tool's Compact8 colour map (PF_R8G8B8A8 sRGB, no UAV). */
	static UTextureRenderTarget2D* MakeRT(int32 InResolution, ETextureRenderTargetFormat InFormat, bool bInUAV, bool bInRGBA8SRGB = false)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Target->RenderTargetFormat = InFormat;
		Target->bCanCreateUAV = bInUAV;
		Target->bAutoGenerateMips = false;
		Target->ClearColor = FLinearColor::Transparent;
		Target->AddressX = TA_Clamp;
		Target->AddressY = TA_Clamp;
		if (bInRGBA8SRGB)
		{
			Target->InitCustomFormat(InResolution, InResolution, PF_R8G8B8A8, /*bInForceLinearGamma*/ false);
		}
		else
		{
			Target->InitAutoFormat(InResolution, InResolution);
		}
		Target->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
		return Target;
	}

	/** Linear (r, g, b, M) and the alpha map's value of one surface output, read back from the RHI textures. */
	struct FReadback
	{
		TArray<FLinearColor> Color;
		TArray<float> Alpha;
	};

	static bool ReadRHI(FTextureResource* InResource, bool bInRenderTarget, bool bInFloat, bool bInSRGB, TArray<FLinearColor>& OutPixels)
	{
		if (!InResource)
		{
			return false;
		}
		OutPixels.Reset();
		ENQUEUE_RENDER_COMMAND(OutputTargetsReadOutput)([InResource, bInRenderTarget, bInFloat, bInSRGB, &OutPixels](FRHICommandListImmediate& RHICmdList)
		{
			FRHITexture* Texture = bInRenderTarget ? static_cast<FTextureRenderTargetResource*>(InResource)->GetRenderTargetTexture().GetReference() : InResource->TextureRHI.GetReference();
			if (!Texture)
			{
				return;
			}
			const FIntPoint Size = Texture->GetDesc().Extent;
			const FIntRect Rect(0, 0, Size.X, Size.Y);
			if (bInFloat)
			{
				TArray<FFloat16Color> Half;
				RHICmdList.ReadSurfaceFloatData(Texture, Rect, Half, CubeFace_PosX, 0, 0);
				OutPixels.SetNumUninitialized(Half.Num());
				for (int32 Index = 0; Index < Half.Num(); ++Index)
				{
					OutPixels[Index] = Half[Index].GetFloats();
				}
			}
			else
			{
				TArray<FColor> Bytes;
				FReadSurfaceDataFlags Flags(RCM_UNorm);
				Flags.SetLinearToGamma(false);
				RHICmdList.ReadSurfaceData(Texture, Rect, Bytes, Flags);
				OutPixels.SetNumUninitialized(Bytes.Num());
				for (int32 Index = 0; Index < Bytes.Num(); ++Index)
				{
					const FColor C = Bytes[Index];
					OutPixels[Index] = bInSRGB ? FLinearColor(C) : FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
					OutPixels[Index].A = C.A / 255.f;
				}
			}
		});
		FlushRenderingCommands();
		return !OutPixels.IsEmpty();
	}

	/** One surface's outputs in a mode. */
	struct FModeTargets
	{
		EMode Mode = EMode::A;
		TStrongObjectPtr<UTextureRenderTarget2D> Color;
		TStrongObjectPtr<UTextureRenderTarget2D> Alpha;
		int64 PersistentBytes = 0;

		~FModeTargets()
		{
			if (Color)
			{
				Color->ReleaseResource();
			}
			if (Alpha)
			{
				Alpha->ReleaseResource();
			}
			FlushRenderingCommands();
		}

		FModeTargets(EMode InMode, int32 InResolution)
			: Mode(InMode)
		{
			const int64 Texels = int64(InResolution) * InResolution;
			switch (InMode)
			{
			case EMode::A:
				Color.Reset(MakeRT(InResolution, RTF_RGBA16f, true));
				Alpha.Reset(MakeRT(InResolution, RTF_RGBA16f, true));
				PersistentBytes = Texels * 16;
				break;
			case EMode::B16R8:
				Color.Reset(MakeRT(InResolution, RTF_RGBA16f, true));
				Alpha.Reset(MakeRT(InResolution, RTF_R8, true));
				PersistentBytes = Texels * 9;
				break;
			case EMode::B8R8:
				Color.Reset(MakeRT(InResolution, RTF_RGBA8, false, /*bInRGBA8SRGB*/ true));
				Alpha.Reset(MakeRT(InResolution, RTF_R8, true));
				PersistentBytes = Texels * 5;
				break;
			}
		}

		void Fill(FCharacterTattooBuilderSurfaceRequest& OutSurface) const
		{
			OutSurface.ColorTarget = Color.Get();
			OutSurface.AlphaTarget = Alpha.Get();
		}

		/** What the material would sample. */
		bool Read(FReadback& Out) const
		{
			bool bOk = true;
			switch (Mode)
			{
			case EMode::A:
			{
				TArray<FLinearColor> AlphaPixels;
				bOk = ReadRHI(Color->GameThread_GetRenderTargetResource(), true, true, false, Out.Color) && ReadRHI(Alpha->GameThread_GetRenderTargetResource(), true, true, false, AlphaPixels);
				Out.Alpha.SetNumUninitialized(AlphaPixels.Num());
				for (int32 Index = 0; Index < AlphaPixels.Num(); ++Index)
				{
					Out.Alpha[Index] = AlphaPixels[Index].R;
				}
				return bOk;
			}
			case EMode::B16R8:
			case EMode::B8R8:
			{
				TArray<FLinearColor> AlphaPixels;
				bOk = ReadRHI(Color->GameThread_GetRenderTargetResource(), true, Mode == EMode::B16R8, Mode == EMode::B8R8, Out.Color)
					&& ReadRHI(Alpha->GameThread_GetRenderTargetResource(), true, false, false, AlphaPixels);
				Out.Alpha.SetNumUninitialized(AlphaPixels.Num());
				for (int32 Index = 0; Index < AlphaPixels.Num(); ++Index)
				{
					Out.Alpha[Index] = AlphaPixels[Index].R;
				}
				return bOk;
			}
			}
			return false;
		}
	};

	struct FDiff
	{
		double MaxRgbLinear = 0.0;
		double MaxColorAlpha = 0.0;
		int32 MaxRgbSrgb8 = 0;
		double MaxAlpha = 0.0;
		int64 PixelsOver1Lsb = 0;
	};

	static FDiff Compare(const FReadback& InRef, const FReadback& InTest)
	{
		FDiff Diff;
		if (InRef.Color.IsEmpty() || InRef.Color.Num() != InTest.Color.Num() || InRef.Alpha.Num() != InTest.Alpha.Num()
			|| InRef.Color.Num() != InRef.Alpha.Num() || InTest.Color.Num() != InTest.Alpha.Num())
		{
			Diff.MaxRgbLinear = 1e9;
			Diff.MaxColorAlpha = 1e9;
			Diff.MaxRgbSrgb8 = MAX_int32;
			Diff.MaxAlpha = 1e9;
			return Diff;
		}
		const int32 Num = InRef.Color.Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FLinearColor& A = InRef.Color[Index];
			const FLinearColor& B = InTest.Color[Index];
			if (!FMath::IsFinite(A.R) || !FMath::IsFinite(A.G) || !FMath::IsFinite(A.B) || !FMath::IsFinite(A.A)
				|| !FMath::IsFinite(B.R) || !FMath::IsFinite(B.G) || !FMath::IsFinite(B.B) || !FMath::IsFinite(B.A)
				|| !FMath::IsFinite(InRef.Alpha[Index]) || !FMath::IsFinite(InTest.Alpha[Index]))
			{
				Diff.MaxRgbLinear = 1e9;
				Diff.MaxColorAlpha = 1e9;
				Diff.MaxRgbSrgb8 = MAX_int32;
				Diff.MaxAlpha = 1e9;
				++Diff.PixelsOver1Lsb;
				continue;
			}
			// Colours are saturated as the material samples them in an 8-bit map; float maps can exceed 1 only by the artwork.
			const FColor SA = FLinearColor(FMath::Clamp(A.R, 0.f, 1.f), FMath::Clamp(A.G, 0.f, 1.f), FMath::Clamp(A.B, 0.f, 1.f), 1.f).ToFColorSRGB();
			const FColor SB = FLinearColor(FMath::Clamp(B.R, 0.f, 1.f), FMath::Clamp(B.G, 0.f, 1.f), FMath::Clamp(B.B, 0.f, 1.f), 1.f).ToFColorSRGB();
			Diff.MaxRgbLinear = FMath::Max3(Diff.MaxRgbLinear, double(FMath::Abs(A.R - B.R)), FMath::Max(double(FMath::Abs(A.G - B.G)), double(FMath::Abs(A.B - B.B))));
			Diff.MaxColorAlpha = FMath::Max(Diff.MaxColorAlpha, double(FMath::Abs(A.A - B.A)));
			const int32 Lsb = FMath::Max3(FMath::Abs(SA.R - SB.R), FMath::Abs(SA.G - SB.G), FMath::Abs(SA.B - SB.B));
			Diff.MaxRgbSrgb8 = FMath::Max(Diff.MaxRgbSrgb8, Lsb);
			Diff.PixelsOver1Lsb += Lsb > 1 ? 1 : 0;
			Diff.MaxAlpha = FMath::Max(Diff.MaxAlpha, double(FMath::Abs(InRef.Alpha[Index] - InTest.Alpha[Index])));
		}
		return Diff;
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderOutputTargetsBenchmarkTest, "CharacterCreationTools.TattooBuilder.Benchmark.OutputTargets",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderOutputTargetsBenchmarkTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::OutputTargetsBenchmark;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("Benchmark.OutputTargets"));
	}
	const UE::CharacterEditTools::Tattoo::Tests::FScopedEndOfPipeGpuTimestamps EndOfPipeTimestamps;
	for (const TCHAR* Name : { TEXT("r.RDG.TransientAllocator"), TEXT("r.RenderTargetPoolMin") })
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
		AddInfo(FString::Printf(TEXT("%s = %s"), Name, Var ? *Var->GetString() : TEXT("(none)")));
	}

	constexpr int32 ArtworkSize = 512;
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Artworks.Emplace(MakeTexture(MakePatternPixels(900 + Index, ArtworkSize), ArtworkSize));
	}
	FlushRenderingCommands();

	struct FSurfaceCase
	{
		FString Name;
		TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer;
	};
	TArray<FSurfaceCase> Surfaces;
	Surfaces.Add({ TEXT("Face"), nullptr });
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> BodyData(UE::CharacterEditTools::Tattoo::Tests::MakeBodyLikeSurfaceData(TEXT("TestBody")));
	if (!TestNotNull(TEXT("Synthetic body-like surface data"), BodyData.Get()))
	{
		return false;
	}
	const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> BodyTransfer = FCharacterTattooBuilderUVTransferBuffers::FindOrCreate(BodyData.Get());
	if (!TestTrue(TEXT("Synthetic body-like transfer buffers"), BodyTransfer.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("Synthetic body transfer matches the benchmark shape"), BodyTransfer->GetNumTriangles(), 51200);
	Surfaces.Add({ TEXT("Body"), BodyTransfer });

	// Flat sheet covering UV [0, 1] for the stamp drag (projected patches, a new patch per drag sample as in the tool).
	const FTestMesh Sheet = MakeFlatMesh(FVector2f(-50.0f, -50.0f), FVector2f(50.0f, 50.0f), 0.0f, 32, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));

	const int32 Resolutions[] = { 2048, 4096 };
	const EMode Modes[] = { EMode::A, EMode::B16R8, EMode::B8R8 };
	const TCHAR* Ops[] = { TEXT("uv_drag"), TEXT("stamp_drag") };
	constexpr int32 NumSamples = 20;

	FString Csv = TEXT("mode,surface,resolution,op,samples,gt_submit_ms_med,rt_ms_med,gpu_ms_med,gpu_ms_p95,resolve_ms_med,resolve_ms_p95,gpu_wall_ms_med,")
		TEXT("persistent_mib,gpu_textures_delta_create_mib,gpu_textures_delta_ops_mib,pool_count_delta_ops,pool_kb_delta_ops,max_diff_rgb_linear,max_diff_color_alpha,max_diff_rgb_srgb8_lsb,pixels_over_1lsb,max_diff_alpha\n");

	for (const int32 Resolution : Resolutions)
	{
		const int32 Gutter = FMath::Clamp(Resolution / 256, 0, 16);
		for (const FSurfaceCase& Surface : Surfaces)
		{
			for (const TCHAR* Op : Ops)
			{
				const bool bStamp = FCString::Strcmp(Op, TEXT("stamp_drag")) == 0;
				FReadback Reference;
				for (const EMode Mode : Modes)
				{
					const double GpuTexturesBefore = QueryGpuTextureMiB();
					FModeTargets Targets(Mode, Resolution);
					const double GpuTexturesCreated = QueryGpuTextureMiB();

					FCharacterTattooBuilderGPUCompositor Gpu;
					Gpu.SetCollectStageTimings(true);
					TArray<double> Gt, Rt, GpuMs, Resolve, Wall;
					uint32 PoolCount0 = 0, PoolKB0 = 0, PoolUsed0 = 0, PoolCount1 = 0, PoolKB1 = 0, PoolUsed1 = 0;
					double GpuTexturesWarm = 0.0;
					int64 Revision = 1;
					bool bFailed = false;
					// Sample 0 = cold (shaders, caches, pool growth); samples 1..NumSamples = drag samples (one moved contribution each).
					for (int32 Sample = 0; Sample <= NumSamples && !bFailed; ++Sample)
					{
						const float T = Sample / float(NumSamples);
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						FRandomStream Random(31337);
						TArray<FCharacterTattooBuilderCompositeLayer> Layers;
						const int32 NumLayers = bStamp ? 3 : 10;
						for (int32 Index = 0; Index < NumLayers; ++Index)
						{
							FCharacterTattooBuilderCompositeLayer Layer = MakeCompositeLayer(Artworks[Index % Artworks.Num()].Get(), Random.FRandRange(0.5f, 1.0f),
								FVector2f(Random.FRandRange(0.2f, 0.8f), Random.FRandRange(0.2f, 0.8f)), FVector2f(Random.FRandRange(0.08f, 0.25f), Random.FRandRange(0.08f, 0.25f)),
								Random.FRandRange(-90.0f, 90.0f));
							if (Index == 0 && !bStamp)
							{
								// The dragged layer.
								Layer.Center += FVector2f(0.2f * T, 0.1f * T);
							}
							Layer.StackIndex = Index;
							Layers.Add(MoveTemp(Layer));
						}
						FCharacterTattooBuilderSurfaceRequest SurfaceRequest;
						SurfaceRequest.Surface = *Surface.Name;
						SurfaceRequest.Resolution = Resolution;
						SurfaceRequest.Layers = MoveTemp(Layers);
						if (Surface.Transfer)
						{
							FCharacterTattooBuilderTransferGeometry Transfer;
							Transfer.Buffers = Surface.Transfer;
							Transfer.GutterPixels = Gutter;
							SurfaceRequest.Transfer = MoveTemp(Transfer);
						}
						Targets.Fill(SurfaceRequest);
						if (bStamp)
						{
							// The dragged stamp: a new projection (patch) per sample, as the tool's drag produces.
							const FCharacterTattooBuilderStampProjector Projector = MakeProjector(FVector3f(-20.0f + 40.0f * T, 10.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f),
								FVector3f(1.0f, 0.0f, 0.0f), FVector2f(25.0f, 25.0f), 5.0f, 0.25f, 30.0f * T);
							SurfaceRequest.Stamps.Add(MakePatchStamp(Artworks[7].Get(), ClipToProjector(Sheet, Projector), 1.0f, Projector.MinFacing, NumLayers));
						}
						Request.Surfaces.Add(MoveTemp(SurfaceRequest));
						FCharacterTattooBuilderCompositeStats Stats;
						if (!SubmitAndWait(Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
						{
							AddError(FString::Printf(TEXT("%s %s %d %s: the composite did not complete or failed."), ModeName(Mode), *Surface.Name, Resolution, Op));
							bFailed = true;
							break;
						}
						if (Sample == 0)
						{
							GRenderTargetPool.GetStats(PoolCount0, PoolKB0, PoolUsed0);
							continue;
						}
						const FCharacterTattooBuilderStageTimings& Stage = Gpu.GetLastStageTimings();
						Gt.Add(Stats.GameThreadMs);
						Rt.Add(Stats.RenderThreadMs);
						GpuMs.Add(Stage.TotalMs);
						Resolve.Add(Stage.ResolveMs);
						Wall.Add(Stage.GpuWallMs);
					}
					if (bFailed)
					{
						continue;
					}
					GRenderTargetPool.GetStats(PoolCount1, PoolKB1, PoolUsed1);
					GpuTexturesWarm = QueryGpuTextureMiB();

					FReadback Readback;
					FDiff Diff;
					if (!Targets.Read(Readback))
					{
						AddError(FString::Printf(TEXT("%s %s %d %s: readback failed."), ModeName(Mode), *Surface.Name, Resolution, Op));
					}
					else if (Mode == EMode::A)
					{
						Reference = MoveTemp(Readback);
						int64 Covered = 0;
						for (const float Coverage : Reference.Alpha)
						{
							Covered += Coverage > 0.0f ? 1 : 0;
						}
						TestTrue(FString::Printf(TEXT("%s %d %s: Float16 reference renders covered texels (%lld)"), *Surface.Name, Resolution, Op, Covered), Covered > 0);
					}
					else
					{
						Diff = Compare(Reference, Readback);
					}
					const FString Row = FString::Printf(TEXT("%s,%s,%d,%s,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%.0f,%.0f,%d,%d,%.6f,%.6f,%d,%lld,%.6f\n"),
						ModeName(Mode), *Surface.Name, Resolution, Op, GpuMs.Num(), Median(Gt), Median(Rt), Median(GpuMs), P95(GpuMs), Median(Resolve), P95(Resolve), Median(Wall),
						Targets.PersistentBytes / (1024.0 * 1024.0), GpuTexturesCreated - GpuTexturesBefore, GpuTexturesWarm - GpuTexturesCreated, int32(PoolCount1) - int32(PoolCount0), int32(PoolKB1) - int32(PoolKB0),
						Diff.MaxRgbLinear, Diff.MaxColorAlpha, Diff.MaxRgbSrgb8, Diff.PixelsOver1Lsb, Diff.MaxAlpha);
					Csv += Row;
					AddInfo(Row.TrimEnd());
					// Acceptance: nothing created per update outside the RDG transient allocator; the 8-bit layouts within 1 sRGB step /
					// 1/255 (+ float16 rounding of the reference) of Float16.
					TestEqual(FString::Printf(TEXT("%s %s %d %s: render-target pool elements created over the drag samples"), ModeName(Mode), *Surface.Name, Resolution, Op),
						int32(PoolCount1) - int32(PoolCount0), 0);
					if (Mode != EMode::A && !Reference.Color.IsEmpty())
					{
						TestTrue(FString::Printf(TEXT("%s %s %d %s: colour within 1 sRGB 8-bit step of Float16 (max %d)"), ModeName(Mode), *Surface.Name, Resolution, Op, Diff.MaxRgbSrgb8),
							Diff.MaxRgbSrgb8 <= 1);
						TestTrue(FString::Printf(TEXT("%s %s %d %s: colour alpha within 1/255 of Float16 (max %.5f)"), ModeName(Mode), *Surface.Name, Resolution, Op, Diff.MaxColorAlpha),
							Diff.MaxColorAlpha <= 1.0 / 255.0 + 1e-4);
						TestTrue(FString::Printf(TEXT("%s %s %d %s: coverage within 1/255 of Float16 (max %.5f)"), ModeName(Mode), *Surface.Name, Resolution, Op, Diff.MaxAlpha),
							Diff.MaxAlpha <= 1.0 / 255.0 + 1e-4);
					}
				}
			}
		}
	}

	const FString Path = GetArtifactDir() / TEXT("output_targets.csv");
	TestTrue(TEXT("output_targets.csv written"), FFileHelper::SaveStringToFile(Csv, *Path));
	AddInfo(FString::Printf(TEXT("Wrote %s"), *Path));
	return true;
}

#endif
