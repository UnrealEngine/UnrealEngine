// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/Event.h"
#include "NNEDenoiserAutoExposure.h"
#include "NNEDenoiserUtils.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeRDG.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::NNEDenoiser::Private
{

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_SHADER_PARAMETER_STRUCT(FAutoExposureTestUploadParameters, )
	RDG_TEXTURE_ACCESS(InputTexture, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoExposureTest, "NNEDenoiser.UnitTests.AutoExposure", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags_FeatureMask | EAutomationTestFlags::EngineFilter)
bool FAutoExposureTest::RunTest(const FString& Parameter)
{
	const int32 Width = 1920;
	const int32 Height = 1088;

	TArray<FLinearColor> TestData;
	TestData.SetNumUninitialized(Width * Height);

	for (int i = 0; i < TestData.Num(); i++)
	{
		TestData[i] = FLinearColor(FMath::FRand(), FMath::FRand(), FMath::FRand(), 1.0);
	}

	FAutoExposure AutoExposure;

	float ResultCPU = 0.0f;
	AutoExposure.Run(TestData, {Width, Height}, ResultCPU);

	TArray<float> ResultRDG;
	ResultRDG.SetNumZeroed(2);

	FEventRef Signal(EEventMode::ManualReset);

	ENQUEUE_RENDER_COMMAND(NNEAutoExposureTest)
	(
		[&TestData, &ResultRDG, AutoExposure, &Signal](FRHICommandListImmediate& RHICmdList) mutable
		{
			ERHIPipeline Pipeline = RHICmdList.GetPipeline();
			if (Pipeline == ERHIPipeline::None)
			{
				RHICmdList.SwitchPipeline(ERHIPipeline::Graphics);
			}

			const uint32 NumBytes = ResultRDG.Num() * sizeof(float);

			FRHIGPUBufferReadback Readback(TEXT("NNEDenoiser.AutoExposureTest.Download"));

			{
				FRDGBuilder	GraphBuilder(RHICmdList);

				const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D({Width, Height}, EPixelFormat::PF_A32B32G32R32F, FClearValueBinding::Black, ETextureCreateFlags::None);
				FRDGTextureRef InputTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("AutoExposureInputTexture"));

				{
					FAutoExposureTestUploadParameters* Parameters = GraphBuilder.AllocParameters<FAutoExposureTestUploadParameters>();
					Parameters->InputTexture = InputTexture;

					GraphBuilder.AddPass(RDG_EVENT_NAME("NNEDenoiser.AutoExposureTest.Upload"), Parameters, ERDGPassFlags::Copy | ERDGPassFlags::NeverCull,
					[&TestData, Parameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
					{
						SCOPED_NAMED_EVENT_TEXT("FAutoExposureTest::Upload", FColor::Magenta);

						RHICmdList.UpdateTexture2D(Parameters->InputTexture->GetRHI(), 0, FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height), Width * sizeof(FLinearColor), reinterpret_cast<const uint8*>(TestData.GetData()));
					});
				}

				FRDGBufferDesc InputBufferDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(float), 2);
				InputBufferDesc.Usage |= EBufferUsageFlags::SourceCopy;
				FRDGBufferRef OutputBuffer = GraphBuilder.CreateBuffer(InputBufferDesc, TEXT("AutoExposureOutputBuffer"));

				AutoExposure.EnqueueRDG(GraphBuilder, InputTexture, OutputBuffer);

				AddEnqueueCopyPass(GraphBuilder, &Readback, OutputBuffer, NumBytes);

				GraphBuilder.Execute();
			}

			FRDGBuilder::WaitForAsyncExecuteTask();

			RHICmdList.SubmitAndBlockUntilGPUIdle();

			const float* Src = static_cast<const float*>(Readback.Lock(NumBytes));
			FPlatformMemory::Memcpy(ResultRDG.GetData(), Src, NumBytes);
			Readback.Unlock();

			Signal->Trigger();
		}
	);

	Signal->Wait();

	UTEST_EQUAL(TEXT("AutoExposure"), ResultRDG[0], ResultCPU);

	return true;
}

#endif //WITH_DEV_AUTOMATION_TESTS

} // namespace UE::NNEDenoiser::Internal
