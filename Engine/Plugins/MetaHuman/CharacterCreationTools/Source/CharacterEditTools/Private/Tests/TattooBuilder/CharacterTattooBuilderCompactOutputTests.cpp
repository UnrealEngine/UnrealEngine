// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestGates.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/AutomationTest.h"
#include "PixelFormat.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Compact8 output maps (ECharacterTattooBuilderOutputFormat): colour R8G8B8A8 sRGB without a UAV (the GPU compositor resolves into a
 * UNORM transient and copies the resolved rect) + coverage R8 with a UAV, against the Float16 layout (2 x RGBA16F).
 * - Output.CompactLayout: the tool's targets (formats and memory, created once over 20 edits).
 * - Compositor.CpuCompactUpload: the CPU backend's 8-bit uploads equal its float uploads within the same tolerance, and the GPU
 *   backend's Compact8 maps within the CPU/GPU parity tolerance.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::CompactOutputTests
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	constexpr int32 Resolution = 2048;
	/** Config::GetGutterPixels(2048) default (Resolution / 256). */
	constexpr int32 Gutter = Resolution / 256;

	/** Linear [0, 1] to the sRGB byte (rounded), the precision of a Compact8 colour map. */
	int32 ToSRGB8(float InLinear)
	{
		const float L = FMath::Clamp(InLinear, 0.f, 1.f);
		const float S = L <= 0.0031308f ? L * 12.92f : 1.055f * FMath::Pow(L, 1.f / 2.4f) - 0.055f;
		return FMath::RoundToInt(S * 255.f);
	}

	struct FLayoutDiff
	{
		/** Max |sRGB byte(A) - sRGB byte(B)| over R, G, B. */
		int32 MaxColorLsb = 0;
		/** Max |A - B| of the colour map's A (coverage) and of the coverage map. */
		float MaxColorA = 0.f;
		float MaxCoverage = 0.f;
		int64 Covered = 0;
	};

	FLayoutDiff CompareLayouts(const TArray<FLinearColor>& InColorA, const TArray<FLinearColor>& InAlphaA, const TArray<FLinearColor>& InColorB, const TArray<FLinearColor>& InAlphaB)
	{
		FLayoutDiff Diff;
		const int32 Num = FMath::Min(FMath::Min(InColorA.Num(), InColorB.Num()), FMath::Min(InAlphaA.Num(), InAlphaB.Num()));
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FLinearColor& A = InColorA[Index];
			const FLinearColor& B = InColorB[Index];
			Diff.MaxColorLsb = FMath::Max(Diff.MaxColorLsb, FMath::Max3(FMath::Abs(ToSRGB8(A.R) - ToSRGB8(B.R)), FMath::Abs(ToSRGB8(A.G) - ToSRGB8(B.G)), FMath::Abs(ToSRGB8(A.B) - ToSRGB8(B.B))));
			Diff.MaxColorA = FMath::Max(Diff.MaxColorA, FMath::Abs(A.A - B.A));
			Diff.MaxCoverage = FMath::Max(Diff.MaxCoverage, FMath::Abs(InAlphaA[Index].R - InAlphaB[Index].R));
			Diff.Covered += InAlphaA[Index].R > 0.f ? 1 : 0;
		}
		return Diff;
	}

	/** 1/255 plus the float16 rounding of the reference's coverage. */
	constexpr float CoverageTolerance = 1.f / 255.f + 1e-3f;

	bool ReadBoth(const FTargets& InTargets, TArray<FLinearColor>& OutColor, TArray<FLinearColor>& OutAlpha)
	{
		return ReadTarget(InTargets.Color.Get(), OutColor) && ReadTarget(InTargets.Alpha.Get(), OutAlpha);
	}

	/** Bytes per surface of a tool output pair, from the RHI textures' formats. */
	int64 GetOutputBytes(const FCharacterTattooBuilderSurfaceOutput& InOutput)
	{
		int64 Bytes = 0;
		for (UTextureRenderTarget2D* Target : { InOutput.Color.Get(), InOutput.Alpha.Get() })
		{
			FTextureRenderTargetResource* Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
			FRHITexture* Texture = Resource ? Resource->GetRenderTargetTexture().GetReference() : nullptr;
			if (Texture)
			{
				const FIntPoint Extent = Texture->GetDesc().Extent;
				Bytes += int64(Extent.X) * Extent.Y * GPixelFormats[Texture->GetFormat()].BlockBytes;
			}
		}
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderOutputCompactLayoutTest, "CharacterCreationTools.TattooBuilder.Output.CompactLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderOutputCompactLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::CompactOutputTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return SkipOrFailWithoutTattooGPU(*this, TEXT("Output.CompactLayout"));
	}
	if (!RHIIsTypedUAVStoreSupported(PF_G8) || !RHIIsTypedUAVStoreSupported(PF_R8G8B8A8))
	{
		AddWarning(TEXT("Compact8 output is unsupported on this RHI; the tool uses its documented Float16 fallback."));
		return true;
	}

	// 1. The tool's live targets: formats, memory, created once.
	{
		const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor(200, 60, 30, 255)));
		const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig(Art.Get()));
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = UE::CharacterEditTools::Tattoo::MakeResolution(Resolution);
			ConfigSurface.OutputFormat = ECharacterTattooBuilderOutputFormat::Compact8;
		}
		Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = Config.Get();
		Params.ToolName = TEXT("TattooBuilderCompactLayout");
		Tool->Initialize(Params);
		ON_SCOPE_EXIT
		{
			Tool->Shutdown();
		};
		FlushRenderingCommands();
		const TArray<FCharacterTattooBuilderSurfaceOutput> Before = Tool->GetOutputs();
		if (!TestEqual(TEXT("Outputs per surface"), Before.Num(), 2))
		{
			return false;
		}
		for (const FCharacterTattooBuilderSurfaceOutput& Output : Before)
		{
			if (!TestTrue(FString::Printf(TEXT("%s: target objects exist"), *Output.Surface.ToString()), Output.Color && Output.Alpha))
			{
				return false;
			}
			FTextureRenderTargetResource* ColorResource = Output.Color->GameThread_GetRenderTargetResource();
			FTextureRenderTargetResource* AlphaResource = Output.Alpha->GameThread_GetRenderTargetResource();
			FRHITexture* Color = ColorResource ? ColorResource->GetRenderTargetTexture().GetReference() : nullptr;
			FRHITexture* Alpha = AlphaResource ? AlphaResource->GetRenderTargetTexture().GetReference() : nullptr;
			if (!TestTrue(FString::Printf(TEXT("%s: targets have RHI textures"), *Output.Surface.ToString()), Color && Alpha))
			{
				return false;
			}
			TestTrue(FString::Printf(TEXT("%s: colour is PF_R8G8B8A8 with TexCreate_SRGB, no UAV"), *Output.Surface.ToString()),
				Color->GetFormat() == PF_R8G8B8A8 && EnumHasAnyFlags(Color->GetFlags(), TexCreate_SRGB) && !EnumHasAnyFlags(Color->GetFlags(), TexCreate_UAV));
			TestTrue(FString::Printf(TEXT("%s: coverage is PF_G8 (R8) with a UAV"), *Output.Surface.ToString()),
				Alpha->GetFormat() == PF_G8 && EnumHasAnyFlags(Alpha->GetFlags(), TexCreate_UAV));
			const double MiB = GetOutputBytes(Output) / (1024.0 * 1024.0);
			AddInfo(FString::Printf(TEXT("%s: Compact8 targets %.1f MiB at %d (Float16: %.1f MiB; at 4096: %.1f vs %.1f MiB)"), *Output.Surface.ToString(), MiB, Resolution,
				16.0 * Resolution * Resolution / (1024.0 * 1024.0), 5.0 * 4096 * 4096 / (1024.0 * 1024.0), 16.0 * 4096 * 4096 / (1024.0 * 1024.0)));
			TestTrue(FString::Printf(TEXT("%s: <= 20 MiB per surface at 2K (%.1f)"), *Output.Surface.ToString(), MiB), MiB <= 20.0 + 1e-6);
		}

		// 20 edits (a drag): the same target objects and RHI textures, never re-created.
		TArray<FRHITexture*> RHITextures;
		for (const FCharacterTattooBuilderSurfaceOutput& Output : Before)
		{
			RHITextures.Add(Output.Color->GameThread_GetRenderTargetResource()->GetRenderTargetTexture().GetReference());
			RHITextures.Add(Output.Alpha->GameThread_GetRenderTargetResource()->GetRenderTargetTexture().GetReference());
		}
		for (int32 Edit = 0; Edit < 20; ++Edit)
		{
			FCharacterTattooBuilderState State;
			State.Layers.Add(MakeLayer(FaceSurface, FVector2D(0.3 + 0.02 * Edit, 0.5), FVector2D(0.2, 0.2), 5.f * Edit, Art.Get()));
			FText Error;
			TestTrue(FString::Printf(TEXT("SetState %d (%s)"), Edit, *Error.ToString()), Tool->SetState(State, Error));
		}
		TestTrue(TEXT("WaitForIdle"), Tool->WaitForIdle(10.f));
		const TArray<FCharacterTattooBuilderSurfaceOutput> After = Tool->GetOutputs();
		if (!TestEqual(TEXT("Outputs remain present after 20 edits"), After.Num(), Before.Num()))
		{
			return false;
		}
		int32 Next = 0;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			if (!TestTrue(FString::Printf(TEXT("%s: targets remain valid after 20 edits"), *After[Index].Surface.ToString()), After[Index].Color && After[Index].Alpha))
			{
				return false;
			}
			FTextureRenderTargetResource* ColorResource = After[Index].Color->GameThread_GetRenderTargetResource();
			FTextureRenderTargetResource* AlphaResource = After[Index].Alpha->GameThread_GetRenderTargetResource();
			if (ColorResource == nullptr || AlphaResource == nullptr)
			{
				AddError(FString::Printf(TEXT("%s: RHI resources remain available after 20 edits"), *After[Index].Surface.ToString()));
				return false;
			}
			TestTrue(FString::Printf(TEXT("%s: the same target objects after 20 edits"), *Before[Index].Surface.ToString()),
				Before[Index].Color == After[Index].Color && Before[Index].Alpha == After[Index].Alpha);
			TestTrue(FString::Printf(TEXT("%s: the same RHI textures after 20 edits"), *Before[Index].Surface.ToString()),
				RHITextures[Next] == ColorResource->GetRenderTargetTexture().GetReference()
				&& RHITextures[Next + 1] == AlphaResource->GetRenderTargetTexture().GetReference());
			Next += 2;
		}
		// The last edit landed in the 8-bit maps.
		const FCharacterTattooBuilderSurfaceOutput* Face = After.FindByPredicate([](const FCharacterTattooBuilderSurfaceOutput& InOutput)
		{
			return InOutput.Surface == FaceSurface;
		});
		if (!TestNotNull(TEXT("Face output remains present after 20 edits"), Face))
		{
			return false;
		}
		{
			TArray<FLinearColor> Coverage;
			int64 Covered = 0;
			if (TestTrue(TEXT("The Face coverage map reads back"), ReadTarget(Face->Alpha.Get(), Coverage)))
			{
				for (const FLinearColor& Pixel : Coverage)
				{
					Covered += Pixel.R > 0.f ? 1 : 0;
				}
			}
			TestTrue(FString::Printf(TEXT("The Face coverage map has the layer (%lld texels)"), Covered), Covered > 0);
			bool bFinalPositionCovered = false;
			const int32 ExclusiveEdgeX = FMath::RoundToInt32(0.775f * (Resolution - 1));
			const int32 CenterY = FMath::RoundToInt32(0.5f * (Resolution - 1));
			for (int32 Y = CenterY - 4; Y <= CenterY + 4; ++Y)
			{
				for (int32 X = ExclusiveEdgeX - 4; X <= ExclusiveEdgeX + 4; ++X)
				{
					const int32 PixelIndex = Y * Resolution + X;
					bFinalPositionCovered |= Coverage.IsValidIndex(PixelIndex) && Coverage[PixelIndex].R > 0.0f;
				}
			}
			TestTrue(TEXT("Coverage reaches the final edit's edge, beyond the previous edit's footprint"), bFinalPositionCovered);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderCompositorCpuCompactUploadTest, "CharacterCreationTools.TattooBuilder.Compositor.CpuCompactUpload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderCompositorCpuCompactUploadTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::CompactOutputTests;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return SkipOrFailWithoutTattooGPU(*this, TEXT("Compositor.CpuCompactUpload"));
	}
	// Generated pattern artwork keeps the upload and CPU/GPU parity checks deterministic without content dependencies.
	constexpr int32 Size = 512;
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Artworks.Emplace(MakeTexture(MakePatternPixels(1500 + Index, Size), Size));
	}
	const FName SurfaceName = FaceSurface;
	auto MakeSurface = [&Artworks, SurfaceName, Size](const FTargets& InTargets)
	{
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		FCharacterTattooBuilderCompositeLayer& First = Layers.AddDefaulted_GetRef();
		First = MakeCompositeLayer(Artworks[0].Get(), 0.9f, FVector2f(0.35f, 0.52f), FVector2f(0.1f, 0.1f), -15.f);
		First.StackIndex = 0;
		FCharacterTattooBuilderCompositeLayer& Second = Layers.AddDefaulted_GetRef();
		Second = MakeCompositeLayer(Artworks[1].Get(), 1.f, FVector2f(0.5f, 0.25f), FVector2f(0.08f, 0.08f), 0.f);
		Second.StackIndex = 1;
		return MakeSurfaceRequest(SurfaceName, Size, MoveTemp(Layers), InTargets);
	};
	const FTargets CpuFloat(Size);
	const FTargets CpuCompact(Size, /*bInCompact*/ true);
	const FTargets GpuFloat(Size);
	const FTargets GpuCompact(Size, /*bInCompact*/ true);
	FCharacterTattooBuilderCPUCompositor Cpu;
	FCharacterTattooBuilderGPUCompositor Gpu;
	int64 Revision = 1;
	for (TPair<ICharacterTattooBuilderCompositor*, const FTargets*> Pair : { TPair<ICharacterTattooBuilderCompositor*, const FTargets*>(&Cpu, &CpuFloat),
		TPair<ICharacterTattooBuilderCompositor*, const FTargets*>(&Cpu, &CpuCompact), TPair<ICharacterTattooBuilderCompositor*, const FTargets*>(&Gpu, &GpuFloat),
		TPair<ICharacterTattooBuilderCompositor*, const FTargets*>(&Gpu, &GpuCompact) })
	{
		FCharacterTattooBuilderCompositeRequest Request;
		Request.Revision = Revision++;
		Request.Surfaces.Add(MakeSurface(*Pair.Value));
		FCharacterTattooBuilderCompositeStats Stats;
		TestTrue(FString::Printf(TEXT("%s composite into %s targets"), *UEnum::GetValueAsString(Pair.Key->GetBackend()), Pair.Value == &CpuFloat || Pair.Value == &GpuFloat ? TEXT("Float16") : TEXT("Compact8")),
			SubmitAndWait(*Pair.Key, MoveTemp(Request), &Stats) && Stats.bSucceeded);
	}
	FlushRenderingCommands();

	TArray<FLinearColor> FloatColor, FloatAlpha, CompactColor, CompactAlpha, GpuFloatColor, GpuFloatAlpha, GpuColor, GpuAlpha;
	if (!TestTrue(TEXT("The maps read back"), ReadBoth(CpuFloat, FloatColor, FloatAlpha) && ReadBoth(CpuCompact, CompactColor, CompactAlpha)
		&& ReadBoth(GpuFloat, GpuFloatColor, GpuFloatAlpha) && ReadBoth(GpuCompact, GpuColor, GpuAlpha)))
	{
		return false;
	}
	// The CPU backend's 8-bit upload: the same encoding as the GPU resolve (sRGB colour, linear A, rounded).
	const FLayoutDiff Upload = CompareLayouts(FloatColor, FloatAlpha, CompactColor, CompactAlpha);
	AddInfo(FString::Printf(TEXT("CPU Compact8 vs CPU Float16: colour max %d sRGB LSB, colour A max %.5f, coverage max %.5f (%lld covered texels)"), Upload.MaxColorLsb,
		Upload.MaxColorA, Upload.MaxCoverage, Upload.Covered));
	TestTrue(TEXT("The CPU backend uploads into Compact8 targets (coverage present)"), Upload.Covered > 0);
	TestTrue(FString::Printf(TEXT("CPU Compact8 colour within 1 sRGB 8-bit step of CPU Float16 (%d)"), Upload.MaxColorLsb), Upload.MaxColorLsb <= 1);
	TestTrue(FString::Printf(TEXT("CPU Compact8 colour A within 1/255 (%.5f)"), Upload.MaxColorA), Upload.MaxColorA <= CoverageTolerance);
	TestTrue(FString::Printf(TEXT("CPU Compact8 coverage within 1/255 (%.5f)"), Upload.MaxCoverage), Upload.MaxCoverage <= CoverageTolerance);

	// CPU vs GPU: enforce the absolute parity tolerances as well as requiring Compact8 to remain within one byte step of Float16 parity.
	const FDiffStats FloatParity = CompareImages(CombineColorAlpha(FloatColor, FloatAlpha), CombineColorAlpha(GpuFloatColor, GpuFloatAlpha), 4.f / 255.f);
	const FDiffStats Parity = CompareImages(CombineColorAlpha(CompactColor, CompactAlpha), CombineColorAlpha(GpuColor, GpuAlpha), 5.f / 255.f);
	AddInfo(FString::Printf(TEXT("CPU vs GPU: Float16 mean %.5f %.5f %.5f %.5f, max %.5f, within 4/255 %.5f; Compact8 mean %.5f %.5f %.5f %.5f, max %.5f, within 5/255 %.5f"),
		FloatParity.MeanAbs[0], FloatParity.MeanAbs[1], FloatParity.MeanAbs[2], FloatParity.MeanAbs[3], FloatParity.MaxAbs, FloatParity.FractionWithinMax,
		Parity.MeanAbs[0], Parity.MeanAbs[1], Parity.MeanAbs[2], Parity.MeanAbs[3], Parity.MaxAbs, Parity.FractionWithinMax));
	for (int32 Channel = 0; Channel < 4; ++Channel)
	{
		TestTrue(FString::Printf(TEXT("CPU vs GPU Float16 channel %d mean <= 1/255 (%.5f)"), Channel, FloatParity.MeanAbs[Channel]),
			FloatParity.MeanAbs[Channel] <= 1.0 / 255.0);
		TestTrue(FString::Printf(TEXT("CPU vs GPU Compact8 channel %d mean <= 1/255 (%.5f)"), Channel, Parity.MeanAbs[Channel]),
			Parity.MeanAbs[Channel] <= 1.0 / 255.0);
		TestTrue(FString::Printf(TEXT("CPU vs GPU Compact8 channel %d mean within 1/255 of Float16's (%.5f vs %.5f)"), Channel, Parity.MeanAbs[Channel], FloatParity.MeanAbs[Channel]),
			Parity.MeanAbs[Channel] <= FloatParity.MeanAbs[Channel] + 1.0 / 255.0);
	}
	TestTrue(FString::Printf(TEXT("CPU vs GPU Float16: at least 99.9%% of pixels within 4/255 (%.5f)"), FloatParity.FractionWithinMax), FloatParity.FractionWithinMax >= 0.999);
	TestTrue(FString::Printf(TEXT("CPU vs GPU Compact8: at least 99.9%% of pixels within 5/255 (%.5f)"), Parity.FractionWithinMax), Parity.FractionWithinMax >= 0.999);
	TestTrue(FString::Printf(TEXT("CPU vs GPU Compact8: as many pixels within 5/255 as Float16 within 4/255 (%.5f vs %.5f)"), Parity.FractionWithinMax, FloatParity.FractionWithinMax),
		Parity.FractionWithinMax >= FloatParity.FractionWithinMax - 1e-4);
	return true;
}

#endif
