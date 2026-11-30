// Copyright Epic Games, Inc. All Rights Reserved.

#include "GlobalShader.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintGpuShaders.h"
#include "MeshPaintGpuUtils.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "ShaderParameterStruct.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	/** Evaluates the shader brush falloff over a grid of radial distance and depth. It exists for the parity test, so it lives with it. */
	class FMeshPaintBrushFalloffTestCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FMeshPaintBrushFalloffTestCS);
		SHADER_USE_PARAMETER_STRUCT(FMeshPaintBrushFalloffTestCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FVector4f, FalloffParams)
			SHADER_PARAMETER(float, FalloffStrength)
			SHADER_PARAMETER(float, StepSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutAmounts)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(FGlobalShaderPermutationParameters const& InParameters)
		{
			return ShouldCompilePaintShader(InParameters.Platform);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FMeshPaintBrushFalloffTestCS, "/Plugin/MeshPainting/Private/MeshPaintBrushFalloffTest.usf", "MainCS", SF_Compute);

	/** Runs the shader falloff for every (radial distance, depth) pair of a square grid. Returns one amount per texel, row by row. */
	static TArray<FLinearColor> RunFalloffShader(UE::MeshPaintingCore::FBrushFalloff const& InFalloff, const float InStepSize, const int32 InGridSize)
	{
		TRefCountPtr<IPooledRenderTarget> Output;
		ENQUEUE_RENDER_COMMAND(MeshPaintBrushFalloffTest)([&Output, InFalloff, InStepSize, InGridSize](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);

			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(InGridSize, InGridSize), PF_R32_FLOAT, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
			const FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("MeshPaint.BrushFalloffTest"));

			FMeshPaintBrushFalloffTestCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMeshPaintBrushFalloffTestCS::FParameters>();
			PassParameters->FalloffParams = FVector4f(InFalloff.Radius, InFalloff.InnerRadius, InFalloff.Depth, InFalloff.InnerDepth);
			PassParameters->FalloffStrength = InFalloff.Strength;
			PassParameters->StepSize = InStepSize;
			PassParameters->OutAmounts = GraphBuilder.CreateUAV(Texture);

			const TShaderMapRef<FMeshPaintBrushFalloffTestCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MeshPaintBrushFalloffTest"), Shader, PassParameters, FComputeShaderUtils::GetGroupCount(FIntPoint(InGridSize, InGridSize), 8));

			GraphBuilder.QueueTextureExtraction(Texture, &Output);
			GraphBuilder.Execute();
		});
		FlushRenderingCommands();

		return ReadTexture(Output->GetRHI());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintBrushFalloffParityTest, "Editor.MeshPainting.Gpu.BrushFalloffParity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintBrushFalloffParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	constexpr int32 GridSize = 33;
	const float Radii[] = { 10.0f, 100.0f };
	const float FalloffFractions[] = { 0.0f, 0.5f, 1.0f };
	const float Strengths[] = { 0.5f, 1.0f };

	for (const float Radius : Radii)
	{
		for (const float FalloffFraction : FalloffFractions)
		{
			for (const float Strength : Strengths)
			{
				FMeshPaintBrush Brush;
				Brush.Radius = Radius;
				Brush.Falloff = FalloffFraction;
				Brush.Strength = Strength;
				const FBrushFalloff Falloff = MakeBrushFalloff(Brush);

				// The grid goes a little past the brush so that the cut off outside it is compared too.
				const float StepSize = Radius * 1.1f / (float)(GridSize - 1);
				const TArray<FLinearColor> GpuAmounts = Tests::RunFalloffShader(Falloff, StepSize, GridSize);
				if (!TestEqual(TEXT("The shader returned the whole grid"), GpuAmounts.Num(), GridSize * GridSize))
				{
					return false;
				}

				int32 NumMismatches = 0;
				float WorstDifference = 0.0f;
				for (int32 Y = 0; Y < GridSize; ++Y)
				{
					for (int32 X = 0; X < GridSize; ++X)
					{
						const float Expected = ComputeBrushFalloff(Falloff, (float)X * StepSize, (float)Y * StepSize);
						const float Difference = FMath::Abs(GpuAmounts[Y * GridSize + X].R - Expected);
						WorstDifference = FMath::Max(WorstDifference, Difference);
						if (Difference > 1.e-5f)
						{
							++NumMismatches;
						}
					}
				}

				TestEqual(FString::Printf(TEXT("Falloff matches (radius %g, falloff %g, strength %g, worst difference %g)"), Radius, FalloffFraction, Strength, WorstDifference), NumMismatches, 0);
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
