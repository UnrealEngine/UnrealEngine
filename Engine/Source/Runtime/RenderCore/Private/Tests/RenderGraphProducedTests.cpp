// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataDrivenShaderPlatformInfo.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphPrivate.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RenderCore::RenderGraphProducedTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FNestedOutputParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, NestedBufferUAV)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FInputParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InputBufferSRV)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FComputeParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputTextureUAV)
		SHADER_PARAMETER_STRUCT_INCLUDE(FNestedOutputParameters, Nested)
		RDG_BUFFER_ACCESS(WrittenBuffer, ERHIAccess::UAVCompute)
		RDG_BUFFER_ACCESS(ReadBuffer, ERHIAccess::SRVCompute)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FRasterParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	struct FProducedResults
	{
		bool bOutputTexture = false;
		bool bNestedBuffer = false;
		bool bWrittenBuffer = false;
		bool bReadBuffer = false;
		bool bUnusedBuffer = false;
		bool bRenderTarget = false;
		bool bDepthStencil = false;
	};

	FProducedResults ExecuteProducedCase(FRHICommandListImmediate& RHICmdList, ERDGBuilderFlags BuilderFlags)
	{
		FProducedResults Results;

		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("HasBeenProducedTest"), BuilderFlags);

		const FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
			FIntPoint(4, 4),
			PF_R8G8B8A8,
			FClearValueBinding::None,
			TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);

		const FRDGTextureDesc DepthDesc = FRDGTextureDesc::Create2D(
			FIntPoint(4, 4),
			PF_DepthStencil,
			FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable);

		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 4);

		FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(ColorDesc, TEXT("HasBeenProduced.OutputTexture"));
		FRDGTextureRef RenderTarget = GraphBuilder.CreateTexture(ColorDesc, TEXT("HasBeenProduced.RenderTarget"));
		FRDGTextureRef DepthStencil = GraphBuilder.CreateTexture(DepthDesc, TEXT("HasBeenProduced.DepthStencil"));
		FRDGBufferRef NestedBuffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("HasBeenProduced.NestedBuffer"));
		FRDGBufferRef WrittenBuffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("HasBeenProduced.WrittenBuffer"));
		FRDGBufferRef UnusedBuffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("HasBeenProduced.UnusedBuffer"));

		// Read-only resources must be external, since reading a resource no pass wrote is a validation error.
		// Input textures stay unbound; they are only there to show inputs are not treated as outputs.
		FRDGBufferRef ReadBuffer = GraphBuilder.RegisterExternalBuffer(AllocatePooledBuffer(BufferDesc, TEXT("HasBeenProduced.ReadBuffer")));

		{
			FComputeParameters* Parameters = GraphBuilder.AllocParameters<FComputeParameters>();
			Parameters->OutputTextureUAV = GraphBuilder.CreateUAV(OutputTexture);
			Parameters->Nested.NestedBufferUAV = GraphBuilder.CreateUAV(NestedBuffer, PF_R32_UINT);
			Parameters->WrittenBuffer = WrittenBuffer;
			Parameters->ReadBuffer = ReadBuffer;

			GraphBuilder.AddPass(RDG_EVENT_NAME("HasBeenProduced.Compute"), Parameters, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, [](FRDGAsyncTask, FRHIComputeCommandList&) {});
		}

		{
			FRasterParameters* Parameters = GraphBuilder.AllocParameters<FRasterParameters>();
			Parameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::ENoAction);
			Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
				DepthStencil,
				ERenderTargetLoadAction::EClear,
				ERenderTargetLoadAction::ENoAction,
				FExclusiveDepthStencil::DepthWrite_StencilNop);

			GraphBuilder.AddPass(RDG_EVENT_NAME("HasBeenProduced.Raster"), Parameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull, [](FRDGAsyncTask, FRHICommandList&) {});
		}

		Results.bOutputTexture = OutputTexture->HasBeenProduced();
		Results.bNestedBuffer = NestedBuffer->HasBeenProduced();
		Results.bWrittenBuffer = WrittenBuffer->HasBeenProduced();
		Results.bReadBuffer = ReadBuffer->HasBeenProduced();
		Results.bUnusedBuffer = UnusedBuffer->HasBeenProduced();
		Results.bRenderTarget = RenderTarget->HasBeenProduced();
		Results.bDepthStencil = DepthStencil->HasBeenProduced();

		GraphBuilder.Execute();

		return Results;
	}

	void TestProducedResults(FAutomationTestBase& Test, const TCHAR* CaseName, const FProducedResults& Results)
	{
		Test.TestTrue(FString::Printf(TEXT("%s.OutputTexture"), CaseName), Results.bOutputTexture);
		Test.TestTrue(FString::Printf(TEXT("%s.NestedBuffer"), CaseName), Results.bNestedBuffer);
		Test.TestTrue(FString::Printf(TEXT("%s.WrittenBuffer"), CaseName), Results.bWrittenBuffer);
		Test.TestFalse(FString::Printf(TEXT("%s.ReadBuffer"), CaseName), Results.bReadBuffer);
		Test.TestFalse(FString::Printf(TEXT("%s.UnusedBuffer"), CaseName), Results.bUnusedBuffer);
		Test.TestTrue(FString::Printf(TEXT("%s.RenderTarget"), CaseName), Results.bRenderTarget);
		Test.TestTrue(FString::Printf(TEXT("%s.DepthStencil"), CaseName), Results.bDepthStencil);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphGraphOutputsTest,
	"System.RenderCore.RDG.GraphOutputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphGraphOutputsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::RenderGraphProducedTests;

	const FShaderParametersMetadata* InputMetadata = FInputParameters::FTypeInfo::GetStructMetadata();
	TestEqual(TEXT("Input.NumOutputs"), InputMetadata->GetGraphOutputs().Num(), 0);

	const FShaderParametersMetadata* ComputeMetadata = FComputeParameters::FTypeInfo::GetStructMetadata();
	const TConstArrayView<FRHIUniformBufferResource> ComputeOutputs = ComputeMetadata->GetGraphOutputs();

	const int32 NestedBufferOffset = int32(STRUCT_OFFSET(FComputeParameters, Nested) + STRUCT_OFFSET(FNestedOutputParameters, NestedBufferUAV));

	if (TestEqual(TEXT("Compute.NumOutputs"), ComputeOutputs.Num(), 4))
	{
		TestEqual(TEXT("Compute.Outputs[0].Offset"), int32(ComputeOutputs[0].MemberOffset), int32(STRUCT_OFFSET(FComputeParameters, OutputTextureUAV)));
		TestEqual(TEXT("Compute.Outputs[0].Type"), int32(ComputeOutputs[0].MemberType), int32(UBMT_RDG_TEXTURE_UAV));
		TestEqual(TEXT("Compute.Outputs[1].Offset"), int32(ComputeOutputs[1].MemberOffset), NestedBufferOffset);
		TestEqual(TEXT("Compute.Outputs[1].Type"), int32(ComputeOutputs[1].MemberType), int32(UBMT_RDG_BUFFER_UAV));
		TestEqual(TEXT("Compute.Outputs[2].Offset"), int32(ComputeOutputs[2].MemberOffset), int32(STRUCT_OFFSET(FComputeParameters, WrittenBuffer)));
		TestEqual(TEXT("Compute.Outputs[2].Type"), int32(ComputeOutputs[2].MemberType), int32(UBMT_RDG_BUFFER_ACCESS));
		TestEqual(TEXT("Compute.Outputs[3].Offset"), int32(ComputeOutputs[3].MemberOffset), int32(STRUCT_OFFSET(FComputeParameters, ReadBuffer)));
		TestEqual(TEXT("Compute.Outputs[3].Type"), int32(ComputeOutputs[3].MemberType), int32(UBMT_RDG_BUFFER_ACCESS));
	}

	const FShaderParametersMetadata* RasterMetadata = FRasterParameters::FTypeInfo::GetStructMetadata();
	const TConstArrayView<FRHIUniformBufferResource> RasterOutputs = RasterMetadata->GetGraphOutputs();

	if (TestEqual(TEXT("Raster.NumOutputs"), RasterOutputs.Num(), 1))
	{
		TestEqual(TEXT("Raster.Outputs[0].Offset"), int32(RasterOutputs[0].MemberOffset), int32(STRUCT_OFFSET(FRasterParameters, RenderTargets)));
		TestEqual(TEXT("Raster.Outputs[0].Type"), int32(RasterOutputs[0].MemberType), int32(UBMT_RENDER_TARGET_BINDING_SLOTS));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphHasBeenProducedTest,
	"System.RenderCore.RDG.HasBeenProduced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphHasBeenProducedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::RenderGraphProducedTests;

	FProducedResults SerialSetup;
	FProducedResults ParallelSetup;

	ENQUEUE_RENDER_COMMAND(TestHasBeenProduced)([&SerialSetup, &ParallelSetup](FRHICommandListImmediate& RHICmdList)
	{
		SerialSetup = ExecuteProducedCase(RHICmdList, ERDGBuilderFlags::None);
		ParallelSetup = ExecuteProducedCase(RHICmdList, ERDGBuilderFlags::ParallelSetup);
	});
	FlushRenderingCommands();

	TestProducedResults(*this, TEXT("SerialSetup"), SerialSetup);
	TestProducedResults(*this, TEXT("ParallelSetup"), ParallelSetup);
	return true;
}

namespace UE::RenderCore::RenderGraphNeverMergeTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FRasterParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	EShaderPlatform FindTiledShaderPlatform()
	{
		if (FDataDrivenShaderPlatformInfo::IsValid(GMaxRHIShaderPlatform) && FDataDrivenShaderPlatformInfo::GetTargetsTiledGPU(GMaxRHIShaderPlatform))
		{
			return GMaxRHIShaderPlatform;
		}

		for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
		{
			const EShaderPlatform ShaderPlatform = (EShaderPlatform)PlatformIndex;

			if (FDataDrivenShaderPlatformInfo::IsValid(ShaderPlatform) && FDataDrivenShaderPlatformInfo::GetTargetsTiledGPU(ShaderPlatform))
			{
				return ShaderPlatform;
			}
		}

		return SP_NumPlatforms;
	}

	struct FMergeCaseResult
	{
		bool bFirstPassSkipsRenderPassEnd = false;
		bool bEmptyPassIsAsync = false;
	};

	FMergeCaseResult ExecuteMergeCase(FRHICommandListImmediate& RHICmdList, EShaderPlatform ShaderPlatform, ERDGPassFlags EmptyPassFlags)
	{
		FMergeCaseResult Result;

		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("NeverMergeTest"), ERDGBuilderFlags::None, ShaderPlatform);

			const FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
				FIntPoint(4, 4),
				PF_R8G8B8A8,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);

			FRDGTextureRef RenderTarget = GraphBuilder.CreateTexture(ColorDesc, TEXT("NeverMergeTest.RenderTarget"));

			FRasterParameters* FirstParameters = GraphBuilder.AllocParameters<FRasterParameters>();
			FirstParameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::EClear);

			FRDGPass* FirstPass = GraphBuilder.AddPass(RDG_EVENT_NAME("NeverMergeTest.First"), FirstParameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull, [](FRDGAsyncTask, FRHICommandList&) {});

			FRDGPass* EmptyPass = GraphBuilder.AddPass(RDG_EVENT_NAME("NeverMergeTest.Empty"), EmptyPassFlags, [FirstPass, &Result](FRDGAsyncTask, FRHICommandList&)
			{
				Result.bFirstPassSkipsRenderPassEnd = FirstPass->SkipRenderPassEnd();
			});
			Result.bEmptyPassIsAsync = EmptyPass->GetTaskMode() == ERDGPassTaskMode::Async;

			FRasterParameters* SecondParameters = GraphBuilder.AllocParameters<FRasterParameters>();
			SecondParameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::ELoad);

			GraphBuilder.AddPass(RDG_EVENT_NAME("NeverMergeTest.Second"), SecondParameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull, [](FRDGAsyncTask, FRHICommandList&) {});

			GraphBuilder.Execute();
		}

		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphNeverMergeEmptyPassTest,
	"System.RenderCore.RDG.NeverMergeEmptyPass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphNeverMergeEmptyPassTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::RenderGraphNeverMergeTests;

	const EShaderPlatform ShaderPlatform = FindTiledShaderPlatform();

	if (ShaderPlatform == SP_NumPlatforms)
	{
		AddInfo(TEXT("No valid tiled GPU shader platform; render pass merging cannot be exercised."));
		return true;
	}

	if (!IsRenderPassMergeEnabled(ShaderPlatform))
	{
		AddInfo(TEXT("Render pass merging is disabled; NeverMerge cannot be exercised."));
		return true;
	}

	FMergeCaseResult DefaultResult;
	FMergeCaseResult NeverMergeResult;

	ENQUEUE_RENDER_COMMAND(TestNeverMergeEmptyPass)([ShaderPlatform, &DefaultResult, &NeverMergeResult](FRHICommandListImmediate& RHICmdList)
	{
		DefaultResult = ExecuteMergeCase(RHICmdList, ShaderPlatform, ERDGPassFlags::None);
		NeverMergeResult = ExecuteMergeCase(RHICmdList, ShaderPlatform, ERDGPassFlags::NeverMerge);
	});
	FlushRenderingCommands();

	TestTrue(TEXT("Default.EmptyPassIsAsync"), DefaultResult.bEmptyPassIsAsync);
	TestTrue(TEXT("NeverMerge.EmptyPassIsAsync"), NeverMergeResult.bEmptyPassIsAsync);
	TestTrue(TEXT("Default.FirstPassSkipsRenderPassEnd"), DefaultResult.bFirstPassSkipsRenderPassEnd);
	TestFalse(TEXT("NeverMerge.FirstPassSkipsRenderPassEnd"), NeverMergeResult.bFirstPassSkipsRenderPassEnd);
	return true;
}

#endif
