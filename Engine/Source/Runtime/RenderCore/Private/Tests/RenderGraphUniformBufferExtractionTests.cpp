// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FRDGUniformBufferExtractionTestParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Texture)
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, TextureSRV)
	SHADER_PARAMETER_RDG_UNIFORM_BLOCK(float4, Block, 1)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FRDGUniformBufferExtractionTestParameters, "RDGUniformBufferExtractionTest");

namespace UE::RenderCore::RenderGraphUniformBufferExtractionTests
{
	struct FExtractionResults
	{
		bool bNullBeforeExecute = false;
		bool bValidAfterExecute = false;
		bool bValidAfterGraph = false;
		bool bLayoutMatches = false;
		bool bViewCreated = false;
	};

	FExtractionResults ExecuteExtractionCase(FRHICommandListImmediate& RHICmdList, ERDGBuilderFlags BuilderFlags)
	{
		FExtractionResults Results;
		TUniformBufferRef<FRDGUniformBufferExtractionTestParameters> ExtractedUniformBuffer;
		TRefCountPtr<IPooledRenderTarget> ExtractedTexture;
		TRefCountPtr<FRDGPooledBuffer> ExtractedBuffer;

		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("UniformBufferExtractionTest"), BuilderFlags);

			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(4, 4), PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("UniformBufferExtractionTest.Texture"));
			AddClearRenderTargetPass(GraphBuilder, Texture);

			const FVector4f BlockData(1.0f, 2.0f, 3.0f, 4.0f);
			FRDGBufferRef Buffer = CreateStructuredBuffer(GraphBuilder, TEXT("UniformBufferExtractionTest.Block"), sizeof(FVector4f), 1, &BlockData, sizeof(BlockData));

			FRDGUniformBufferExtractionTestParameters* Parameters = GraphBuilder.AllocParameters<FRDGUniformBufferExtractionTestParameters>();
			Parameters->Texture = Texture;
			Parameters->TextureSRV = GraphBuilder.CreateSRV(Texture);
			Parameters->Block = GraphBuilder.CreateSRV(Buffer);
			TRDGUniformBufferRef<FRDGUniformBufferExtractionTestParameters> UniformBuffer = GraphBuilder.CreateUniformBuffer(Parameters);

			GraphBuilder.QueueUniformBufferExtraction(UniformBuffer, &ExtractedUniformBuffer);
			Results.bNullBeforeExecute = !ExtractedUniformBuffer.IsValid();

			GraphBuilder.QueueTextureExtraction(Texture, &ExtractedTexture, ERDGResourceExtractionFlags::AllowTransient);
			GraphBuilder.QueueBufferExtraction(Buffer, &ExtractedBuffer);

			GraphBuilder.Execute();
			Results.bValidAfterExecute = ExtractedUniformBuffer.IsValid();
		}

		Results.bValidAfterGraph = ExtractedUniformBuffer.IsValid() && ExtractedTexture.IsValid() && ExtractedBuffer.IsValid();
		Results.bLayoutMatches = ExtractedUniformBuffer.IsValid() && ExtractedUniformBuffer->GetLayoutPtr() == FRDGUniformBufferExtractionTestParameters::FTypeInfo::GetStructMetadata()->GetLayoutPtr();

		if (ExtractedUniformBuffer.IsValid())
		{
			const TArray<TRefCountPtr<FRHIResource>>& ResourceTable = ExtractedUniformBuffer->GetResourceTable();
			const int32 NumLayoutResources = ExtractedUniformBuffer->GetLayout().Resources.Num();
			const bool bHasNullResource = ResourceTable.ContainsByPredicate([](const TRefCountPtr<FRHIResource>& Resource) { return !Resource; });
			Results.bViewCreated = ResourceTable.Num() == NumLayoutResources && NumLayoutResources == 3 && !bHasNullResource;
		}

		return Results;
	}

	void TestExtractionResults(FAutomationTestBase& Test, const TCHAR* CaseName, const FExtractionResults& Results)
	{
		Test.TestTrue(FString::Printf(TEXT("%s.NullBeforeExecute"), CaseName), Results.bNullBeforeExecute);
		Test.TestTrue(FString::Printf(TEXT("%s.ValidAfterExecute"), CaseName), Results.bValidAfterExecute);
		Test.TestTrue(FString::Printf(TEXT("%s.ValidAfterGraph"), CaseName), Results.bValidAfterGraph);
		Test.TestTrue(FString::Printf(TEXT("%s.LayoutMatches"), CaseName), Results.bLayoutMatches);
		Test.TestTrue(FString::Printf(TEXT("%s.ViewCreated"), CaseName), Results.bViewCreated);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphUniformBufferExtractionTest,
	"System.RenderCore.RDG.UniformBufferExtraction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FRenderGraphUniformBufferExtractionTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::RenderGraphUniformBufferExtractionTests;

	FExtractionResults Serial;
	FExtractionResults ParallelSetup;
	FExtractionResults ParallelExecute;

	ENQUEUE_RENDER_COMMAND(TestUniformBufferExtraction)([&Serial, &ParallelSetup, &ParallelExecute](FRHICommandListImmediate& RHICmdList)
	{
		Serial = ExecuteExtractionCase(RHICmdList, ERDGBuilderFlags::None);
		ParallelSetup = ExecuteExtractionCase(RHICmdList, ERDGBuilderFlags::ParallelSetup);
		ParallelExecute = ExecuteExtractionCase(RHICmdList, ERDGBuilderFlags::ParallelSetup | ERDGBuilderFlags::ParallelExecute);
	});
	FlushRenderingCommands();

	TestExtractionResults(*this, TEXT("Serial"), Serial);
	TestExtractionResults(*this, TEXT("ParallelSetup"), ParallelSetup);
	TestExtractionResults(*this, TEXT("ParallelExecute"), ParallelExecute);
	return true;
}

#endif
