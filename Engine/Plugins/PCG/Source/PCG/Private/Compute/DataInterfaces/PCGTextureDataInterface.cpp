// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTextureDataInterface.h"

#include "PCGData.h"
#include "Compute/PCGDataBinding.h"
#include "Data/PCGTextureData.h"

#include "GlobalRenderResources.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "TextureResource.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "Engine/Texture.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTextureDataInterface)

void UPCGTextureDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	// TODO: Support texture2d array, texture3d. UNiagaraDataInterfaceRenderTarget2D and related are useful references.

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("GetTexCoords"))
		.AddReturnType(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2)
		.AddParam(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("Sample"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Float, 2);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGTextureDataInterfaceParameters,)
	SHADER_PARAMETER_TEXTURE(Texture2D, Texture)
	SHADER_PARAMETER_SAMPLER(SamplerState, Sampler)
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

UComputeDataProvider* UPCGTextureDataInterface::CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGTextureDataInterface::CreateDataProvider);
	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);

	TObjectPtr<UPCGTextureDataProvider> DataProvider = NewObject<UPCGTextureDataProvider>();

	// Take any input pin label alias to obtain the data from the input data collection.
	check(!DownstreamInputPinLabelAliases.IsEmpty());
	const TArray<FPCGTaggedData> TaggedDatas = Binding->InputDataCollection.GetInputsByPin(DownstreamInputPinLabelAliases[0]);

	if (!TaggedDatas.IsEmpty() && ensure(TaggedDatas[0].Data))
	{
		// There should only be one texture data
		// TODO: Bindless resources to handle multiple textures
		ensure(TaggedDatas.Num() == 1); 

		if (const UPCGBaseTextureData* BaseTextureData = Cast<UPCGBaseTextureData>(TaggedDatas[0].Data))
		{
			DataProvider->TextureRHI = BaseTextureData->GetTextureRHI();
			DataProvider->Filter = BaseTextureData->Filter;
		}
		else
		{
			ensureMsgf(false, TEXT("Unsupported data type encountered by texture data interface: '%s'"), *TaggedDatas[0].Data->GetName());
		}
	}

	return DataProvider;
}

FPCGTextureDataProviderProxy::FPCGTextureDataProviderProxy(FTextureRHIRef InTextureRHI, EPCGTextureFilter InFilter)
	: TextureRHI(InTextureRHI)
{
	switch (InFilter)
	{
	case EPCGTextureFilter::Point:
		SamplerRHI = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		break;
	default:
		ensureMsgf(false, TEXT("Unrecognized texture filter setting, falling back to bilinear."));
	case EPCGTextureFilter::Bilinear: // Falls through
		SamplerRHI = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		break;
	}
}

FComputeDataProviderRenderProxy* UPCGTextureDataProvider::GetRenderProxy()
{
	return new FPCGTextureDataProviderProxy(TextureRHI, Filter);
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
		Parameters.Texture = TextureRHI ? (FRHITexture*)TextureRHI : (FRHITexture*)GBlackTexture->TextureRHI;
		Parameters.Sampler = SamplerRHI;
	}
}
