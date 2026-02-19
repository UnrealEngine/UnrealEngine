// Copyright Epic Games, Inc. All Rights Reserved.

#include "RHIBindlessTests.h"

#include "CommonRenderResources.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIDescriptorRange.h"
#include "RHIGPUReadback.h"
#include "RHIResourceUtils.h"
#include "RHITestsCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterMacros.h"
#include "ShaderPlatformConfig.h"

bool RHIBindlessTests::Test_ResourceCollection(FRHICommandListImmediate& RHICmdList)
{
	if (!GRHIGlobals.bSupportsBindless || !IsBindlessEnabledForAnyGraphics(FShaderPlatformConfig::GetBindlessConfiguration(GMaxRHIShaderPlatform)))
	{
		return true;
	}

	const uint32 BufferContents[] = { 1, 2, 3, 4 };
	const uint32 TextureContents[] = { 1 };

	const FRHIBufferCreateDesc BufferDesc =
		FRHIBufferCreateDesc::CreateByteAddress(TEXT("ResourceCollection_Buffer"), sizeof(BufferContents), sizeof(BufferContents[0]))
		.SetInitialState(ERHIAccess::SRVMask)
		.SetInitActionInitializer();
	TRHIBufferInitializer<uint32> BufferInitializer = RHICmdList.CreateBufferInitializer(BufferDesc);
	{
		BufferInitializer.WriteArray(MakeConstArrayView(BufferContents));
	}
	FBufferRHIRef TestBuffer = BufferInitializer.Finalize();

	FRHIViewDesc::FBufferSRV::FInitializer BufferSRVDesc = FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Raw);
	FShaderResourceViewRHIRef BufferSRV = RHICmdList.CreateShaderResourceView(TestBuffer, BufferSRVDesc);

	const FRHITextureCreateDesc TextureDesc =
		FRHITextureCreateDesc::Create2D(TEXT("ResourceCollection_Texture"), 1, 1, PF_R32_UINT)
		.SetInitialState(ERHIAccess::SRVMask)
		.SetInitActionInitializer();
	FRHITextureInitializer TextureInitializer = RHICmdList.CreateTextureInitializer(TextureDesc);
	{
		TextureInitializer.GetTexture2DSubresource(0).WriteData(&TextureContents[0], sizeof(TextureContents));
	}
	FTextureRHIRef TestTexture = TextureInitializer.Finalize();

	// Empty
	{
		FRHIResourceCollectionRef EmptyCollection = RHICmdList.CreateResourceCollection({});
	}

	// Normal Creation
	{
		TArray<FRHIResourceCollectionMember> Members;
		Members.Emplace(BufferSRV.GetReference());
		Members.Emplace(TestTexture.GetReference());

		FRHIResourceCollectionRef ResourceCollection = RHICmdList.CreateResourceCollection(Members);
	}

	// Updates
	{
		TArray<FRHIResourceCollectionMember> Members;
		Members.Emplace(BufferSRV.GetReference());
		Members.Emplace(TestTexture.GetReference());

		FRHIResourceCollectionRef ResourceCollection = RHICmdList.CreateResourceCollection(Members);

		RHICmdList.UpdateResourceCollection(ResourceCollection, 0, Members);
	}

	return true;
}

class FDescriptorRangeFillFromTexturesCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDescriptorRangeFillFromTexturesCS);
	SHADER_USE_PARAMETER_STRUCT(FDescriptorRangeFillFromTexturesCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSizeX = 1;
	static constexpr uint32 ThreadGroupSizeY = 1;

	static bool ShouldCompilePermutation(const FShaderPermutationParameters& Parameters)
	{
		return IsBindlessEnabledForAnyGraphics(FShaderPlatformConfig::GetBindlessConfiguration(Parameters.Platform))
			&& FDataDrivenShaderPlatformInfo::GetSupportsDescriptorRange(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), ThreadGroupSizeY);

		OutEnvironment.CompilerFlags.Add(CFLAG_SupportsMinimalBindless);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_UAV(RWBuffer<float4>, OutputUAV)
		SHADER_PARAMETER_DESCRIPTOR_RANGE(FDescriptorRange, DescriptorRange)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDescriptorRangeFillFromTexturesCS, "/Plugin/RHITests/Private/TestDescriptorRange.usf", "FillFromTextures", SF_Compute);

bool RHIBindlessTests::Test_DescriptorRange(FRHICommandListImmediate& RHICmdList)
{
	if (!GRHIGlobals.bSupportsBindless || !GRHIGlobals.bSupportsDescriptorRange || !IsBindlessEnabledForAnyGraphics(FShaderPlatformConfig::GetBindlessConfiguration(GMaxRHIShaderPlatform)))
	{
		return true;
	}

	const FColor TextureColors[6] =
	{
		FColor::White,
		FColor::Black,
		FColor::Red,
		FColor::Green,
		FColor::Blue,
		FColor::Yellow,
	};

	TArray<FTextureRHIRef> Textures;
	TArray<FShaderResourceViewRHIRef> SRVs;

	{
		const FRHITextureCreateDesc TextureDesc =
			FRHITextureCreateDesc::Create2D(TEXT("Test_DescriptorRange"), 1, 1, PF_R8G8B8A8)
			.SetInitialState(ERHIAccess::SRVCompute)
			.SetInitActionInitializer();

		for (FColor TextureColor : TextureColors)
		{
			uint32 Color = TextureColor.ToPackedABGR();

			FRHITextureInitializer Initializer = RHICmdList.CreateTextureInitializer(TextureDesc);
			Initializer.GetTexture2DSubresource(0).WriteData(&Color, sizeof(Color));
			Textures.Emplace(Initializer.Finalize());
		}

		const FRHIViewDesc::FTextureSRV::FInitializer SRVInit =
			FRHIViewDesc::CreateTextureSRV()
			.SetDimension(TextureDesc.Dimension)
			.SetFormat(PF_R8G8B8A8)
			.SetMipRange(0, 1);

		for (const FTextureRHIRef& Texture : Textures)
		{
			SRVs.Emplace(RHICmdList.CreateShaderResourceView(Texture, SRVInit));
		}
	}

	FRHIDescriptorRangeDesc RangeDesc;
	RangeDesc.Count = Textures.Num();
	RangeDesc.TypeMask = ERHIDescriptorTypeMask::SRV;

	TArray<FRHIDescriptorResource> Resources;
	for (const FShaderResourceViewRHIRef& SRV : SRVs)
	{
		Resources.Emplace(SRV.GetReference());
	}

	FDescriptorRangeRHIRef DescriptorRange = RHICmdList.CreateDescriptorRange(RangeDesc, Resources);

	if (!DescriptorRange)
	{
		UE_LOG(LogRHIUnitTestCommandlet, Display, TEXT("Unable to allocate RHI Descriptor Range. Assuming it is not implemented for the current platform."));
		return true;
	}

	FRHIBufferCreateDesc OutputBufferDesc =
		FRHIBufferCreateDesc::CreateStructured<FLinearColor>(TEXT("OutputUAV"), Resources.Num())
		.AddUsage(EBufferUsageFlags::UnorderedAccess)
		.SetInitialState(ERHIAccess::UAVCompute);
	FBufferRHIRef OutputBuffer = RHICmdList.CreateBuffer(OutputBufferDesc);

	FUnorderedAccessViewRHIRef OutputUAV = RHICmdList.CreateUnorderedAccessView(
		OutputBuffer,
		FRHIViewDesc::CreateBufferUAV()
			.SetType(FRHIViewDesc::EBufferType::Structured)
			.SetStride(OutputBufferDesc.Stride).SetNumElements(Resources.Num())
	);

	{
		TShaderMapRef< FDescriptorRangeFillFromTexturesCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
		const uint32 NumThreadGroups = FMath::DivideAndRoundUp<uint32>(Resources.Num(), FDescriptorRangeFillFromTexturesCS::ThreadGroupSizeX);

		FDescriptorRangeFillFromTexturesCS::FParameters Parameters;
		Parameters.OutputUAV = OutputUAV;
		Parameters.DescriptorRange = DescriptorRange;
		//Parameters.DescriptorRange_StartIndex = DescriptorRange->GetShaderData().StartIndex;
		//Parameters.DescriptorRange_Count = DescriptorRange->GetShaderData().Count;
		
		FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FIntVector(NumThreadGroups, 1, 1));

		RHICmdList.Transition(FRHITransitionInfo(OutputUAV, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));
	}

	FRHIGPUBufferReadback OutputBufferReadback(TEXT("OutputUAVReadback"));
	OutputBufferReadback.EnqueueCopy(RHICmdList, OutputBuffer, OutputBufferDesc.Size);

	// Sync the GPU. Unfortunately we can't use the fences because not all RHIs implement them yet.
	RHICmdList.BlockUntilGPUIdle();
	RHICmdList.FlushResources();

	bool bExpectedResult = true;

	{
		const FLinearColor* OutputData = reinterpret_cast<const FLinearColor*>(OutputBufferReadback.Lock(OutputBufferDesc.Size));
		for (int32 Index = 0; Index < Resources.Num(); Index++)
		{
			const FLinearColor ExpectedColor = FLinearColor(TextureColors[Index]);
			const FLinearColor ActualColor = OutputData[Index];

			if (ExpectedColor != ActualColor)
			{
				UE_LOG(LogRHIUnitTestCommandlet, Error, TEXT("Test failed. \"Descriptor Range\"\n\nIndex: %d;"
					" Expected Data: (%.2f, %.2f, %.2f, %.2f); Actual Data: (%.2f, %.2f, %.2f, %.2f);"),
					Index,
					ExpectedColor.R, ExpectedColor.G, ExpectedColor.B, ExpectedColor.A,
					ActualColor.R, ActualColor.G, ActualColor.B, ActualColor.A
					);

				bExpectedResult = false;
				break;
			}
		}
		OutputBufferReadback.Unlock();

		if (bExpectedResult)
		{
			UE_LOG(LogRHIUnitTestCommandlet, Display, TEXT("Test passed. \"Descriptor Range\""));
		}
	}

	return bExpectedResult;
}

