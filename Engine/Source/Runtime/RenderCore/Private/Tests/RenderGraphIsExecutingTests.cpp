// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphPrivate.h"
#include "RenderingThread.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RenderCore::RenderGraphIsExecutingTests
{
	BEGIN_SHADER_PARAMETER_STRUCT(FRasterParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	struct FIsExecutingResults
	{
		bool bSetup = true;
		bool bAsyncPass = false;
		bool bAsyncPassOnRenderThread = true;
		bool bAwaitPass = false;
		bool bImmediatePass = false;
		bool bDispatchPassLaunch = false;
		bool bAfterExecute = true;
	};

	FIsExecutingResults ExecuteIsExecutingCase(FRHICommandListImmediate& RHICmdList, ERDGBuilderFlags BuilderFlags)
	{
		FIsExecutingResults Results;
		FIsExecutingResults* ResultsPtr = &Results;

		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("IsExecutingTest"), BuilderFlags);

			Results.bSetup = UE::RDG::IsExecuting();

			GraphBuilder.AddPass(RDG_EVENT_NAME("IsExecutingTest.Async"), ERDGPassFlags::NeverCull, [ResultsPtr](FRDGAsyncTask, FRHICommandList&)
			{
				ResultsPtr->bAsyncPass = UE::RDG::IsExecuting();
				ResultsPtr->bAsyncPassOnRenderThread = IsInRenderingThread();
			});

			GraphBuilder.AddPass(RDG_EVENT_NAME("IsExecutingTest.Await"), ERDGPassFlags::NeverCull, [ResultsPtr](FRHICommandList&)
			{
				ResultsPtr->bAwaitPass = UE::RDG::IsExecuting();
			});

			GraphBuilder.AddPass(RDG_EVENT_NAME("IsExecutingTest.Immediate"), ERDGPassFlags::NeverCull, [ResultsPtr](FRHICommandListImmediate&)
			{
				ResultsPtr->bImmediatePass = UE::RDG::IsExecuting();
			});

			const FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
				FIntPoint(4, 4),
				PF_R8G8B8A8,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);

			FRDGTextureRef RenderTarget = GraphBuilder.CreateTexture(ColorDesc, TEXT("IsExecutingTest.RenderTarget"));

			FRasterParameters* DispatchParameters = GraphBuilder.AllocParameters<FRasterParameters>();
			DispatchParameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::EClear);

			GraphBuilder.AddDispatchPass(RDG_EVENT_NAME("IsExecutingTest.Dispatch"), DispatchParameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull, [ResultsPtr](FRDGDispatchPassBuilder& DispatchPassBuilder)
			{
				ResultsPtr->bDispatchPassLaunch = UE::RDG::IsExecuting();

				FRHICommandList* RHICmdListDispatch = DispatchPassBuilder.CreateCommandList();

				if (!RHICmdListDispatch->IsSubCommandList())
				{
					RHICmdListDispatch->EndRenderPass();
				}

				RHICmdListDispatch->FinishRecording();
			});

			GraphBuilder.Execute();
		}

		FRDGBuilder::WaitForAsyncExecuteTask();

		Results.bAfterExecute = UE::RDG::IsExecuting();
		return Results;
	}

	void TestIsExecutingResults(FAutomationTestBase& Test, const TCHAR* CaseName, const FIsExecutingResults& Results)
	{
		Test.TestFalse(FString::Printf(TEXT("%s.Setup"), CaseName), Results.bSetup);
		Test.TestTrue(FString::Printf(TEXT("%s.AsyncPass"), CaseName), Results.bAsyncPass);
		Test.TestTrue(FString::Printf(TEXT("%s.AwaitPass"), CaseName), Results.bAwaitPass);
		Test.TestTrue(FString::Printf(TEXT("%s.ImmediatePass"), CaseName), Results.bImmediatePass);
		Test.TestTrue(FString::Printf(TEXT("%s.DispatchPassLaunch"), CaseName), Results.bDispatchPassLaunch);
		Test.TestFalse(FString::Printf(TEXT("%s.AfterExecute"), CaseName), Results.bAfterExecute);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenderGraphIsExecutingTest,
	"System.RenderCore.RDG.IsExecuting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenderGraphIsExecutingTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::RenderGraphIsExecutingTests;

	FIsExecutingResults SerialExecute;
	FIsExecutingResults ParallelExecute;

	ENQUEUE_RENDER_COMMAND(TestIsExecuting)([&SerialExecute, &ParallelExecute](FRHICommandListImmediate& RHICmdList)
	{
		SerialExecute = ExecuteIsExecutingCase(RHICmdList, ERDGBuilderFlags::None);
		ParallelExecute = ExecuteIsExecutingCase(RHICmdList, ERDGBuilderFlags::ParallelExecute);
	});
	FlushRenderingCommands();

	TestIsExecutingResults(*this, TEXT("SerialExecute"), SerialExecute);
	TestIsExecutingResults(*this, TEXT("ParallelExecute"), ParallelExecute);

	if (ParallelExecute.bAsyncPassOnRenderThread)
	{
		AddInfo(TEXT("ParallelExecute ran the async pass on the render thread; the task path was not exercised."));
	}

	{
		UE::RDG::Private::FExecutingScope OuterScope;
		{
			UE::RDG::Private::FExecutingScope InnerScope;
		}

		TestTrue(TEXT("NestedScope.InnerRestoresOuter"), UE::RDG::IsExecuting());
	}

	TestFalse(TEXT("NestedScope.OuterRestoresNone"), UE::RDG::IsExecuting());

	return true;
}

#endif
