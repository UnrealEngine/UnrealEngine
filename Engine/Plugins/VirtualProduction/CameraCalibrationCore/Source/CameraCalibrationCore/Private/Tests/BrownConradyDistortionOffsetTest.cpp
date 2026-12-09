// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BrownConradyDULensDistortionModelHandler.h"
#include "BrownConradyUDLensDistortionModelHandler.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GlobalShader.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

namespace BrownConradyOffsetTest
{
constexpr int32 Size = 64;

// Double-precision reference. Inversion uses a numerical Newton solve rather than
// the fixed-point iteration shared by the production CPU and material paths.
FVector2D Polynomial(FVector2D UV, const FLensDistortionState& State, bool bUD)
{
	const FVector2D UCenter = FVector2D(0.5) + State.ImageCenter.DistortionOffset;
	const FVector2D DCenter = State.ImageCenter.PrincipalPoint + State.ImageCenter.DistortionOffset;
	const FVector2D P = (UV - (bUD ? UCenter : DCenter)) / State.FocalLengthInfo.FxFy;
	const TArray<float>& K = State.DistortionInfo.Parameters;
	const double R2 = P.SizeSquared();
	const double Radial = (1.0 + K[0] * R2 + K[1] * R2 * R2 + K[2] * R2 * R2 * R2)
		/ (1.0 + K[3] * R2 + K[4] * R2 * R2 + K[5] * R2 * R2 * R2);
	const FVector2D Tangential(
		2.0 * K[6] * P.X * P.Y + K[7] * (R2 + 2.0 * P.X * P.X),
		K[6] * (R2 + 2.0 * P.Y * P.Y) + 2.0 * K[7] * P.X * P.Y);
	return (P * Radial + Tangential) * State.FocalLengthInfo.FxFy + (bUD ? DCenter : UCenter);
}

FVector2D Inverse(FVector2D UV, const FLensDistortionState& State, bool bUD)
{
	FVector2D P = UV;
	constexpr double H = 1.e-5;
	for (int32 Iteration = 0; Iteration < 20; ++Iteration)
	{
		const FVector2D Error = Polynomial(P, State, bUD) - UV;
		if (Error.SizeSquared() < 1.e-24)
		{
			break;
		}
		const FVector2D DX = (Polynomial(P + FVector2D(H, 0), State, bUD)
			- Polynomial(P - FVector2D(H, 0), State, bUD)) / (2 * H);
		const FVector2D DY = (Polynomial(P + FVector2D(0, H), State, bUD)
			- Polynomial(P - FVector2D(0, H), State, bUD)) / (2 * H);
		const double Det = DX.X * DY.Y - DY.X * DX.Y;
		P -= FVector2D(DY.Y * Error.X - DY.X * Error.Y, DX.X * Error.Y - DX.Y * Error.X) / Det;
	}
	return P;
}

FVector2D Map(FVector2D UV, const FLensDistortionState& State, bool bUD, bool bDistort)
{
	return bUD == bDistort ? Polynomial(UV, State, bUD) : Inverse(UV, State, bUD);
}

struct FCase
{
	const TCHAR* Name;
	FLensDistortionState State;
};

TArray<FCase> MakeCases()
{
	FLensDistortionState State;
	State.FocalLengthInfo.FxFy = FVector2D(0.85, 1.15);
	State.ImageCenter.PrincipalPoint = FVector2D(0.5);
	State.DistortionInfo.Parameters.Init(0.0f, 8);
	TArray<FCase> Cases;
	Cases.Add({ TEXT("Identity"), State });
	State.ImageCenter.PrincipalPoint = FVector2D(0.47, 0.54);
	State.ImageCenter.DistortionOffset = FVector2D(0.08, -0.06);
	Cases.Add({ TEXT("PrincipalPointOnly"), State });
	State.DistortionInfo.Parameters = { 0.12f, -0.025f, 0.004f, 0.015f, -0.003f, 0.0005f, 0.004f, -0.006f };
	State.ImageCenter.DistortionOffset = FVector2D::ZeroVector;
	Cases.Add({ TEXT("ZeroOffset"), State });
	State.ImageCenter.DistortionOffset = FVector2D(0.08, -0.06);
	Cases.Add({ TEXT("PositiveOffset"), State });
	State.ImageCenter.DistortionOffset = FVector2D(-0.09, 0.07);
	Cases.Add({ TEXT("NegativeOffset"), State });
	State.ImageCenter.DistortionOffset = FVector2D::ZeroVector;
	Cases.Add({ TEXT("ResetOffset"), State });
	return Cases;
}

UWorld* GetWorld()
{
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor)
		{
			return Context.World();
		}
	}
	return nullptr;
}

double MaxComponent(FVector2D Value)
{
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y))
	{
		return TNumericLimits<double>::Max();
	}
	return FMath::Max(FMath::Abs(Value.X), FMath::Abs(Value.Y));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBrownConradyOffsetRenderingTest,
	"VirtualProduction.CameraCalibration.BrownConrady.DistortionOffsetRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FBrownConradyOffsetRenderingTest::RunTest(const FString& Parameters)
{
	using namespace BrownConradyOffsetTest;
	for (double NonFinite : { std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity() })
	{
		TestTrue(TEXT("Non-finite X cannot be hidden by finite Y"), MaxComponent(FVector2D(NonFinite, 0)) == TNumericLimits<double>::Max());
		TestTrue(TEXT("Non-finite Y cannot be hidden by finite X"), MaxComponent(FVector2D(0, NonFinite)) == TNumericLimits<double>::Max());
	}
	UWorld* World = GetWorld();
	if (!TestNotNull(TEXT("An editor world is available"), World))
	{
		return false;
	}

	// Optional raw GPU readbacks for external Python analysis/visualization. No assets are saved.
	FString OutputDirectory;
	FParse::Value(FCommandLine::Get(), TEXT("BrownConradyTestOutput="), OutputDirectory);
	if (!OutputDirectory.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*OutputDirectory, true);
	}

	TStrongObjectPtr<UTextureRenderTarget2D> ComputeTarget(NewObject<UTextureRenderTarget2D>(World));
	ComputeTarget->bCanCreateUAV = true;
	ComputeTarget->InitCustomFormat(Size, Size, PF_G32R32F, true);
	ComputeTarget->UpdateResourceImmediate(true);
	// Vulkan's linear-color readback does not support RG float formats. Convert the
	// actual two-channel GPU output to RGBA32f without changing the maps under test.
	TStrongObjectPtr<UTextureRenderTarget2D> ReadbackTarget(NewObject<UTextureRenderTarget2D>(World));
	ReadbackTarget->InitCustomFormat(Size, Size, PF_A32B32G32R32F, true);
	ReadbackTarget->UpdateResourceImmediate(true);

	for (bool bUD : { true, false })
	{
		TStrongObjectPtr<ULensDistortionModelHandlerBase> Handler(bUD
			? static_cast<ULensDistortionModelHandlerBase*>(NewObject<UBrownConradyUDLensDistortionModelHandler>(World))
			: static_cast<ULensDistortionModelHandlerBase*>(NewObject<UBrownConradyDULensDistortionModelHandler>(World)));
		Handler->CreateDisplacementMaps(FIntPoint(Size, Size));
		Handler->SetOverscanFactor(1.0f);
		// The first processing call requests any missing material shader permutations.
		// Wait for those jobs before testing, rather than accepting the initial empty maps.
		Handler->ProcessCurrentDistortion();
		GShaderCompilingManager->FinishAllCompilation();
		FlushRenderingCommands();

		for (const FCase& Case : MakeCases())
		{
			const FString Label = FString::Printf(TEXT("%s/%s"), bUD ? TEXT("UD") : TEXT("DU"), Case.Name);
			Handler->SetDistortionState(Case.State);
			Handler->ProcessCurrentDistortion();
			FlushRenderingCommands();

			TArray<FVector2D> UVs;
			for (int32 Y = 0; Y < Size; ++Y)
			{
				for (int32 X = 0; X < Size; ++X)
				{
					UVs.Emplace((X + 0.5) / Size, (Y + 0.5) / Size);
				}
			}
			const TArray<FVector2D> CPU = Handler->GetDistortedUVs(UVs);
			double CPUError = 0.0;
			double ReferenceResidual = 0.0;
			for (int32 Index = 0; Index < UVs.Num(); ++Index)
			{
				CPUError = FMath::Max(CPUError, MaxComponent(CPU[Index] - Map(UVs[Index], Case.State, bUD, true)));
				ReferenceResidual = FMath::Max(ReferenceResidual,
					MaxComponent(Polynomial(Inverse(UVs[Index], Case.State, bUD), Case.State, bUD) - UVs[Index]));
			}
			TestTrue(Label + TEXT(" reference inverse converges"), ReferenceResidual < 1.e-10);
			TestTrue(Label + TEXT(" CPU agrees with reference"), CPUError < 2.e-6);

			for (bool bDistort : { true, false })
			{
				const FVector2D Border[] = { {0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5} };
				double ExpectedOverscan = 1.0;
				for (FVector2D UV : Border)
				{
					const FVector2D Mapped = Map(UV, Case.State, bUD, bDistort);
					const double X = UV.X == 0.5 ? 1.0 : (Mapped.X - 0.5) / (UV.X - 0.5);
					const double Y = UV.Y == 0.5 ? 1.0 : (Mapped.Y - 0.5) / (UV.Y - 0.5);
					ExpectedOverscan = FMath::Max(ExpectedOverscan, FMath::Max(X, Y));
				}
				const float ActualOverscan = bDistort ? Handler->ComputeInverseOverscanFactor() : Handler->ComputeOverscanFactor();
				TestTrue(Label + TEXT(" CPU overscan agrees with reference"), FMath::Abs(ActualOverscan - ExpectedOverscan) < 2.e-6);
			}

			auto CheckReadback = [this, &Label, &OutputDirectory, &UVs, &ReadbackTarget](UTextureRenderTarget2D* Target,
				const FString& Path, TFunctionRef<FVector2D(FVector2D)> Expected, double Tolerance)
			{
				FTextureRenderTargetResource* Source = Target->GameThread_GetRenderTargetResource();
				FTextureRenderTargetResource* Readback = ReadbackTarget->GameThread_GetRenderTargetResource();
				ENQUEUE_RENDER_COMMAND(BrownConradyOffsetTestReadback)(
					[Source, Readback](FRHICommandListImmediate& RHICmdList)
					{
						FRDGBuilder GraphBuilder(RHICmdList);
						FRDGTextureRef Input = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Source->TextureRHI, TEXT("OffsetTestSource")));
						FRDGTextureRef Output = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Readback->TextureRHI, TEXT("OffsetTestReadback")));
						AddDrawTexturePass(GraphBuilder, GetGlobalShaderMap(GMaxRHIShaderPlatform), Input, Output, FRDGDrawTextureInfo());
						GraphBuilder.Execute();
					});
				FlushRenderingCommands();
				TArray<FLinearColor> Pixels;
				FReadSurfaceDataFlags Flags(RCM_MinMax);
				Flags.SetLinearToGamma(false);
				if (!TestTrue(Label + TEXT("/") + Path + TEXT(" readback"),
					Readback->ReadLinearColorPixels(Pixels, Flags))
					|| !TestEqual(TEXT("Readback size"), Pixels.Num(), Size * Size))
				{
					return;
				}
				double MaximumError = 0.0;
				bool bFinite = true;
				FString CSV;
				if (!OutputDirectory.IsEmpty())
				{
					CSV = TEXT("u,v,actual_x,actual_y,expected_x,expected_y\n");
				}
				for (int32 Index = 0; Index < Pixels.Num(); ++Index)
				{
					const FVector2D Actual(Pixels[Index].R, Pixels[Index].G);
					const FVector2D Reference = Expected(UVs[Index]);
					bFinite &= FMath::IsFinite(Actual.X) && FMath::IsFinite(Actual.Y);
					MaximumError = FMath::Max(MaximumError, MaxComponent(Actual - Reference));
					if (!OutputDirectory.IsEmpty())
					{
						CSV += FString::Printf(TEXT("%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n"),
							UVs[Index].X, UVs[Index].Y, Actual.X, Actual.Y, Reference.X, Reference.Y);
					}
				}
				const FString FullLabel = Label + TEXT("/") + Path;
				TestTrue(FullLabel + TEXT(" finite"), bFinite);
				TestTrue(FullLabel + TEXT(" matches reference"), MaximumError < Tolerance);
				AddInfo(FString::Printf(TEXT("%s: max UV error %.9g (limit %.9g)"), *FullLabel, MaximumError, Tolerance));
				if (!OutputDirectory.IsEmpty())
				{
					TestTrue(TEXT("Write raw readback"), FFileHelper::SaveStringToFile(CSV,
						*FPaths::Combine(OutputDirectory, FullLabel.Replace(TEXT("/"), TEXT("_")) + TEXT(".csv"))));
				}
			};

			// Material names describe the image operation; sampling uses the opposite UV mapping.
			CheckReadback(Handler->GetUndistortionDisplacementMap(), TEXT("UndistortionMaterial"),
				[&](FVector2D UV) { return Map(UV, Case.State, bUD, true) - UV; }, 1.e-4);
			CheckReadback(Handler->GetDistortionDisplacementMap(), TEXT("DistortionMaterial"),
				[&](FVector2D UV) { return Map(UV, Case.State, bUD, false) - UV; }, 1.e-4);

			for (bool bOverscan : { false, true })
			{
				const float InverseOverscan = bOverscan ? 1.15f : 1.0f;
				const float CameraOverscan = bOverscan ? 1.1f : 1.0f;
				FTextureRenderTargetResource* Resource = ComputeTarget->GameThread_GetRenderTargetResource();
				ULensDistortionModelHandlerBase* HandlerPtr = Handler.Get();
				const FLensDistortionState State = Case.State;
				ENQUEUE_RENDER_COMMAND(BrownConradyOffsetTestCompute)(
					[HandlerPtr, Resource, State, InverseOverscan, CameraOverscan](FRHICommandListImmediate& RHICmdList)
					{
						FRDGBuilder GraphBuilder(RHICmdList);
						FRDGTextureRef Output = GraphBuilder.RegisterExternalTexture(
							CreateRenderTarget(Resource->TextureRHI, TEXT("BrownConradyOffsetTest")));
						HandlerPtr->ExecuteDistortionShader(GraphBuilder, State, InverseOverscan, CameraOverscan, FVector2D(36, 24), Output);
						GraphBuilder.Execute();
					});
				FlushRenderingCommands();
				CheckReadback(ComputeTarget.Get(), bOverscan ? TEXT("ComputeOverscan") : TEXT("Compute"),
					[&](FVector2D UV)
					{
						const FVector2D Input = (UV - FVector2D(0.5)) * InverseOverscan * CameraOverscan + FVector2D(0.5);
						return (Polynomial(Input, Case.State, bUD) - Input) / CameraOverscan;
					}, 2.e-6);
			}
			AddInfo(FString::Printf(TEXT("%s: CPU max UV error %.9g"), *Label, CPUError));
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
