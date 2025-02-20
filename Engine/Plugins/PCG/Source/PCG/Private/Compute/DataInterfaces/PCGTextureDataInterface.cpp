// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTextureDataInterface.h"

#include "PCGData.h"
#include "Compute/PCGDataBinding.h"
#include "Data/PCGTextureData.h"

#include "GlobalRenderResources.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "SystemTextures.h"
#include "TextureResource.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "Engine/Texture.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTextureDataInterface)

#define LOCTEXT_NAMESPACE "PCGTextureDataInterface"

void UPCGTextureDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	// TODO: Support texture3d, etc. UNiagaraDataInterfaceRenderTarget2D and related are useful references.

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("GetTexCoords"))
		.AddReturnType(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("Sample"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("Sample"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SampleWorldPos"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SampleWorldPos"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Float, 2);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGTextureDataInterfaceParameters,)
	SHADER_PARAMETER_RDG_TEXTURE_SRV_ARRAY(Texture2D, Texture, [PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES]) // TODO: Pick a max value and document somewhere + do validation
	SHADER_PARAMETER_SAMPLER_ARRAY(SamplerState, Sampler, [PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES])
	SHADER_PARAMETER_ARRAY(FVector4f, TextureBounds, [PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES])
END_SHADER_PARAMETER_STRUCT()

void UPCGTextureDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGTextureDataInterfaceParameters>(UID);
}

TCHAR const* UPCGTextureDataInterface::TemplateFilePath = TEXT("/Plugin/PCG/Private/PCGTextureDataInterface.ush");

TCHAR const* UPCGTextureDataInterface::GetShaderVirtualPath() const
{
	return TemplateFilePath;
}

void UPCGTextureDataInterface::GetShaderHash(FString& InOutKey) const
{
	GetShaderFileHash(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5).AppendString(InOutKey);
}

void UPCGTextureDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	FString TemplateFile;
	if (ensure(LoadShaderSourceFile(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr)))
	{
		OutHLSL += FString::Format(*TemplateFile, TemplateArgs);
	}
}

UComputeDataProvider* UPCGTextureDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGTextureDataProvider>();
}

void UPCGTextureDataProvider::Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGTextureDataProvider::Initialize);

	Super::Initialize(InDataInterface, InBinding, InInputMask, InOutputMask);

	const UPCGTextureDataInterface* DataInterface = CastChecked<UPCGTextureDataInterface>(InDataInterface);
	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);

	// Take any input pin label alias to obtain the data from the input data collection.
	check(!DataInterface->DownstreamInputPinLabelAliases.IsEmpty());
	const TArray<FPCGTaggedData> InputTaggedData = Binding->InputDataCollection.GetInputsByPin(DataInterface->DownstreamInputPinLabelAliases[0]);

	if (InputTaggedData.Num() >= PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES)
	{
		UE_LOG(LogPCG, Warning, TEXT("Texture data interface on pin '%s' received too many data items (%d), only first %d valid textures will be used."),
			*DataInterface->DownstreamInputPinLabelAliases[0].ToString(),
			InputTaggedData.Num(),
			PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES);
	}

	const int NumInputTextures = FMath::Min(InputTaggedData.Num(), (int)PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES);

	TextureInfos.SetNum(NumInputTextures);

	for (int InputTextureIndex = 0; InputTextureIndex < NumInputTextures; ++InputTextureIndex)
	{
		const UPCGBaseTextureData* TextureData = Cast<UPCGBaseTextureData>(InputTaggedData[InputTextureIndex].Data);
		if (!ensure(TextureData))
		{
			UE_LOG(LogPCG, Error, TEXT("Unsupported data type encountered by texture data interface: '%s'"),
				InputTaggedData[InputTextureIndex].Data ? *InputTaggedData[InputTextureIndex].Data->GetName() : TEXT("NULL"));
			continue;
		}

		FPCGInputTextureInfo& TextureInfo = TextureInfos[InputTextureIndex];

		TextureInfo.Texture = TextureData->GetTextureRHI();
		TextureInfo.ResourceType = TextureData->GetTextureResourceType();
		TextureInfo.Filter = TextureData->Filter;
		TextureInfo.TextureBounds = TextureData->GetBounds();
		TextureInfo.SliceIndex = TextureData->GetTextureSlice();

		if (TextureInfo.ResourceType == EPCGTextureResourceType::ExportedTexture)
		{
			TextureInfo.ExportedTexture = TextureData->GetRefCountedTexture();
		}

		if (TextureInfo.Texture)
		{
			TextureInfo.bIsTextureArray = TextureInfo.Texture->GetDesc().Dimension == ETextureDimension::Texture2DArray;
		}
	}
}

FComputeDataProviderRenderProxy* UPCGTextureDataProvider::GetRenderProxy()
{
	return new FPCGTextureDataProviderProxy(TextureInfos);
}

void UPCGTextureDataProvider::Reset()
{
	TextureInfos.Empty();

	Super::Reset();
}

bool FPCGTextureDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	if (InValidationData.ParameterStructSize != sizeof(FParameters))
	{
		return false;
	}

	return true;
}

void FPCGTextureDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];

		for (int BindingIndex = 0; BindingIndex < PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES; ++BindingIndex)
		{
			Parameters.Texture[BindingIndex] = TextureSRV[BindingIndex];

			if (BindingIndex < TextureInfos.Num())
			{
				Parameters.TextureBounds[BindingIndex] = FVector4f(
					TextureInfos[BindingIndex].TextureBounds.Min.X,
					TextureInfos[BindingIndex].TextureBounds.Min.Y,
					TextureInfos[BindingIndex].TextureBounds.Max.X,
					TextureInfos[BindingIndex].TextureBounds.Max.Y);

				switch (TextureInfos[BindingIndex].Filter)
				{
				case EPCGTextureFilter::Point:
					Parameters.Sampler[BindingIndex] = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
					break;
				default:
					ensureMsgf(false, TEXT("Unrecognized texture filter setting, falling back to bilinear."));
				case EPCGTextureFilter::Bilinear: // Falls through
					Parameters.Sampler[BindingIndex] = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
					break;
				}
			}
			else
			{
				Parameters.TextureBounds[BindingIndex] = FVector4f::Zero();
				Parameters.Sampler[BindingIndex] = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			}
		}
	}
}

void FPCGTextureDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	FRDGTextureRef DummyTextureRDG = nullptr;

	for (int DataIndex = 0; DataIndex < PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES; ++DataIndex)
	{
		FRDGTextureRef TextureRDG = nullptr;

		if (DataIndex < TextureInfos.Num())
		{
			if (TextureInfos[DataIndex].ResourceType == EPCGTextureResourceType::TextureObject && TextureInfos[DataIndex].Texture)
			{
				TextureRDG = GraphBuilder.RegisterExternalTexture(
					CreateRenderTarget(TextureInfos[DataIndex].Texture, *FText::Format(LOCTEXT("RenderTargetDebugName", "PCGDataInterfaceRenderTarget_{0}"), DataIndex).ToString()));
			}
			else if (TextureInfos[DataIndex].ResourceType == EPCGTextureResourceType::ExportedTexture && TextureInfos[DataIndex].ExportedTexture)
			{
				TextureRDG = GraphBuilder.RegisterExternalTexture(TextureInfos[DataIndex].ExportedTexture);
			}
		}

		if (!TextureRDG)
		{
			if (!DummyTextureRDG)
			{
				// Copied from GSystemTextures.GetBlackDummy(GraphBuilder));
				const FRHITextureCreateDesc DummyTextureDesc =
					FRHITextureCreateDesc::Create2D(TEXT("PCGDummyTexture"), 1, 1, PF_G8)
					.SetFlags(ETextureCreateFlags::ShaderResource);

				FTextureRHIRef Texture = RHICreateTexture(DummyTextureDesc);

				{
					uint32 DestStride;
					float* DestBuffer = (float*)RHILockTexture2D(Texture, 0, RLM_WriteOnly, DestStride, false);
					*DestBuffer = 0;
					RHIUnlockTexture2D(Texture, 0, false);
				}

				// Create a dummy texture to bind.
				TRefCountPtr<IPooledRenderTarget> BlackDummyTarget = CreateRenderTarget(Texture, TEXT("PCGDummyRenderTarget"));
				check(BlackDummyTarget.IsValid());

				DummyTextureRDG = GraphBuilder.RegisterExternalTexture(BlackDummyTarget);
			}

			// Fallback to blank dummy texture if no texture was provided.
			TextureRDG = DummyTextureRDG;
		}

		if (DataIndex < TextureInfos.Num() && TextureInfos[DataIndex].bIsTextureArray && TextureRDG != DummyTextureRDG)
		{
			TextureSRV[DataIndex] = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForSlice(TextureRDG, TextureInfos[DataIndex].SliceIndex));
		}
		else
		{
			TextureSRV[DataIndex] = GraphBuilder.CreateSRV(TextureRDG);
		}
	}
}

#undef LOCTEXT_NAMESPACE
