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
#include "ComputeFramework/ComputeKernelPermutationSet.h"
#include "ComputeFramework/ComputeKernelPermutationVector.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "Engine/Texture.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTextureDataInterface)

#define LOCTEXT_NAMESPACE "PCGTextureDataInterface"

namespace PCGTextureDataInterfaceConstants
{
	const TCHAR* EnableMultipleTextureObjectsPermutationName = TEXT("ENABLE_MULTIPLE_TEXTURE_OBJECTS");
}

FPCGTextureBindingInfo::FPCGTextureBindingInfo(const UPCGBaseTextureData* InTextureData)
{
	check(InTextureData);

	ResourceType = InTextureData->GetTextureResourceType();
	Texture = InTextureData->GetTextureRHI();
	Filter = InTextureData->Filter;
	TextureBounds = InTextureData->GetBounds();

	if (ResourceType == EPCGTextureResourceType::ExportedTexture)
	{
		ExportedTexture = InTextureData->GetRefCountedTexture();
	}

	if (Texture)
	{
		bIsTextureArray = Texture->GetDesc().Dimension == ETextureDimension::Texture2DArray;
	}
}

bool FPCGTextureBindingInfo::operator==(const FPCGTextureBindingInfo& Other) const
{
	return ResourceType == Other.ResourceType
		&& Texture == Other.Texture
		&& ExportedTexture == Other.ExportedTexture
		&& bIsTextureArray == Other.bIsTextureArray
		&& Filter == Other.Filter
		&& TextureBounds == Other.TextureBounds;
}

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
	SHADER_PARAMETER_RDG_TEXTURE_SRV_ARRAY(Texture2D, Texture, [PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS])
	SHADER_PARAMETER_RDG_TEXTURE_SRV_ARRAY(Texture2DArray, TextureArray, [PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS])
	SHADER_PARAMETER_SAMPLER_ARRAY(SamplerState, Sampler, [PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS])
	SHADER_PARAMETER_ARRAY(FVector4f, TextureBounds, [PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS])
	SHADER_PARAMETER(uint32, NumTextureInfos)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FUintVector3>, TextureInfos)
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

void UPCGTextureDataInterface::GetDefines(FComputeKernelDefinitionSet& OutDefinitionSet) const
{
	OutDefinitionSet.Defines.Add(FComputeKernelDefinition(TEXT("MAX_NUM_BINDINGS"), FString::FromInt(PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS)));
}

void UPCGTextureDataInterface::GetPermutations(FComputeKernelPermutationVector& OutPermutationVector) const
{
	OutPermutationVector.AddPermutation(PCGTextureDataInterfaceConstants::EnableMultipleTextureObjectsPermutationName, /*NumValues=*/2);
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

	for (int I = 0; I < InputTaggedData.Num(); ++I)
	{
		const FPCGTaggedData& TaggedData = InputTaggedData[I];
		const UPCGBaseTextureData* TextureData = Cast<UPCGBaseTextureData>(TaggedData.Data);

		if (!ensure(TextureData))
		{
			UE_LOG(LogPCG, Error, TEXT("Unsupported data type encountered by texture data interface: '%s'"), TaggedData.Data ? *TaggedData.Data->GetName() : TEXT("NULL"));
			continue;
		}

		FPCGTextureBindingInfo BindingInfo(TextureData);
		int32 BindingIndex = BindingInfos.Find(BindingInfo);

		if (BindingIndex == INDEX_NONE)
		{
			if (BindingInfos.Num() < PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS)
			{
				BindingIndex = BindingInfos.Add(MoveTemp(BindingInfo));
			}
			else
			{
				UE_LOG(LogPCG, Warning, TEXT("Texture data interface on pin '%s' received too many textures to bind. Only the first %d textures will be bound."),
					*DataInterface->DownstreamInputPinLabelAliases[0].ToString(),
					PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS);
				continue;
			}
		}

		FPCGTextureInfo& TextureInfo = TextureInfos.Emplace_GetRef();
		TextureInfo.BindingIndex = BindingIndex;
		TextureInfo.SliceIndex = TextureData->GetTextureSlice();
	}
}

FComputeDataProviderRenderProxy* UPCGTextureDataProvider::GetRenderProxy()
{
	return new FPCGTextureDataProviderProxy(BindingInfos, TextureInfos);
}

void UPCGTextureDataProvider::Reset()
{
	BindingInfos.Empty();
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

struct FPCGTextureDataInterfacePermutationIds
{
	uint32 EnableMultipleTextureObjects = 0;
 
	FPCGTextureDataInterfacePermutationIds(const FComputeKernelPermutationVector& PermutationVector)
	{
		static FString Name(PCGTextureDataInterfaceConstants::EnableMultipleTextureObjectsPermutationName);
		static uint32 Hash = GetTypeHash(Name);
		EnableMultipleTextureObjects = PermutationVector.GetPermutationBits(Name, Hash, /*Value=*/1);
	}
};

void FPCGTextureDataProviderProxy::GatherPermutations(FPermutationData& InOutPermutationData) const
{
	FPCGTextureDataInterfacePermutationIds PermutationIds(InOutPermutationData.PermutationVector);
	for (int32 InvocationIndex = 0; InvocationIndex < InOutPermutationData.NumInvocations; ++InvocationIndex)
	{
		InOutPermutationData.PermutationIds[InvocationIndex] |= (BindingInfos.Num() > 1 ? PermutationIds.EnableMultipleTextureObjects : 0);
	}
}

void FPCGTextureDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];

		for (int BindingIndex = 0; BindingIndex < PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS; ++BindingIndex)
		{
			Parameters.Texture[BindingIndex] = TextureSRV[BindingIndex];
			Parameters.TextureArray[BindingIndex] = TextureArraySRV[BindingIndex];

			if (BindingIndex < BindingInfos.Num())
			{
				Parameters.TextureBounds[BindingIndex] = FVector4f(
					BindingInfos[BindingIndex].TextureBounds.Min.X,
					BindingInfos[BindingIndex].TextureBounds.Min.Y,
					BindingInfos[BindingIndex].TextureBounds.Max.X,
					BindingInfos[BindingIndex].TextureBounds.Max.Y);

				switch (BindingInfos[BindingIndex].Filter)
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

			Parameters.NumTextureInfos = TextureInfos.Num();
			Parameters.TextureInfos = TextureInfosBufferSRV;
		}
	}
}

void FPCGTextureDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	CreateTextureSRVs(GraphBuilder);
	PackTextureInfos(GraphBuilder);
}

void FPCGTextureDataProviderProxy::CreateTextureSRVs(FRDGBuilder& GraphBuilder)
{
	// Outside loop so we only create them when necessary, and then share across bindings.
	FRDGTextureRef DummyTextureRDG = nullptr;
	FRDGTextureRef DummyTextureArrayRDG = nullptr;

	for (int BindingIndex = 0; BindingIndex < PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS; ++BindingIndex)
	{
		// Default to blank dummy texture if no texture was provided.
		FRDGTextureRef TextureRDG = nullptr;
		FRDGTextureRef TextureArrayRDG = nullptr;

		if (BindingIndex < BindingInfos.Num())
		{
			FRDGTextureRef TempRDG = nullptr;

			if (BindingInfos[BindingIndex].ResourceType == EPCGTextureResourceType::TextureObject && BindingInfos[BindingIndex].Texture)
			{
				TempRDG = GraphBuilder.RegisterExternalTexture(
					CreateRenderTarget(BindingInfos[BindingIndex].Texture, *FText::Format(LOCTEXT("RenderTargetDebugName", "PCGDataInterfaceRenderTarget_{0}"), BindingIndex).ToString()));
			}
			else if (BindingInfos[BindingIndex].ResourceType == EPCGTextureResourceType::ExportedTexture && BindingInfos[BindingIndex].ExportedTexture)
			{
				TempRDG = GraphBuilder.RegisterExternalTexture(BindingInfos[BindingIndex].ExportedTexture);
			}

			if (BindingInfos[BindingIndex].bIsTextureArray)
			{
				TextureArrayRDG = TempRDG;
			}
			else
			{
				TextureRDG = TempRDG;
			}
		}

		if (TextureRDG == nullptr)
		{
			if (DummyTextureRDG == nullptr)
			{
				DummyTextureRDG = CreateDummyTexture(GraphBuilder);
				check(DummyTextureRDG);
			}

			TextureRDG = DummyTextureRDG;
		}

		if (TextureArrayRDG == nullptr)
		{
			if (DummyTextureArrayRDG == nullptr)
			{
				DummyTextureArrayRDG = CreateDummyTextureArray(GraphBuilder);
				check(DummyTextureArrayRDG);
			}

			TextureArrayRDG = DummyTextureArrayRDG;
		}

		TextureSRV[BindingIndex] = GraphBuilder.CreateSRV(TextureRDG);
		TextureArraySRV[BindingIndex] = GraphBuilder.CreateSRV(TextureArrayRDG);
	}
}

void FPCGTextureDataProviderProxy::PackTextureInfos(FRDGBuilder& GraphBuilder)
{
	// Layout:
	// - TextureInfo0
	//   - uint32 - BindingIndex
	//   - uint32 - SliceIndex (aka TextureIndex if bound to a TextureArray, 0 otherwise.)
	//   - uint32 - IsTextureArray
	// - TextureInfo1
	// - TextureInfo2
	// - ...

	if (!TextureInfos.IsEmpty())
	{
		const FRDGBufferDesc TextureInfosDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector3), TextureInfos.Num());

		FRDGBufferRef TextureInfosBuffer = GraphBuilder.CreateBuffer(TextureInfosDesc, TEXT("PCGTextureInfosBuffer"));
		TextureInfosBufferSRV = GraphBuilder.CreateSRV(TextureInfosBuffer);

		TArray<FUintVector3> TextureInfosPackedData;
		TextureInfosPackedData.SetNumUninitialized(TextureInfos.Num());

		for (int TextureInfoIndex = 0; TextureInfoIndex < TextureInfos.Num(); ++TextureInfoIndex)
		{
			const FPCGTextureInfo& TextureInfo = TextureInfos[TextureInfoIndex];
			const FPCGTextureBindingInfo& BindingInfo = BindingInfos[TextureInfo.BindingIndex];
			TextureInfosPackedData[TextureInfoIndex] = FUintVector3(TextureInfo.BindingIndex, TextureInfo.SliceIndex, BindingInfo.bIsTextureArray);
		}

		GraphBuilder.QueueBufferUpload(TextureInfosBuffer, MakeArrayView(TextureInfosPackedData));
	}
	else
	{
		TextureInfosBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FUintVector3))));
	}
}

FRDGTextureRef FPCGTextureDataProviderProxy::CreateDummyTexture(FRDGBuilder& GraphBuilder)
{
	// Copied from GSystemTextures.GetBlackDummy(). We cannot use GSystemTextures.GetDefaultTexture2D because it
	// can fail depending on the callstack leading to the compute graph execution.

	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("PCGDummyTexture"), 1, 1, PF_G8)
		.SetFlags(ETextureCreateFlags::ShaderResource);

	FTextureRHIRef Texture = RHICreateTexture(Desc);

	{
		uint32 DestStride;
		uint8* DestBuffer = (uint8*)RHILockTexture2D(Texture, 0, RLM_WriteOnly, DestStride, false);
		*DestBuffer = 0;
		RHIUnlockTexture2D(Texture, 0, false);
	}

	// Create a dummy texture to bind.
	TRefCountPtr<IPooledRenderTarget> BlackDummyTarget = CreateRenderTarget(Texture, TEXT("PCGDummyRenderTarget"));
	check(BlackDummyTarget.IsValid());

	return GraphBuilder.RegisterExternalTexture(BlackDummyTarget);
}

FRDGTextureRef FPCGTextureDataProviderProxy::CreateDummyTextureArray(FRDGBuilder& GraphBuilder)
{
	// Copied from GSystemTextures.GetBlackDummy(). We cannot use GSystemTextures.GetDefaultTexture because it
	// can fail depending on the callstack leading to the compute graph execution.

	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2DArray(TEXT("PCGDummyTextureArray"), 1, 1, 1, PF_G8)
		.SetFlags(ETextureCreateFlags::ShaderResource);

	FTextureRHIRef Texture = RHICreateTexture(Desc);

	{
		uint32 DestStride;
		uint8* DestBuffer = (uint8*)RHILockTexture2D(Texture, 0, RLM_WriteOnly, DestStride, false);
		*DestBuffer = 0;
		RHIUnlockTexture2D(Texture, 0, false);
	}

	// Create a dummy texture to bind.
	TRefCountPtr<IPooledRenderTarget> BlackDummyTarget = CreateRenderTarget(Texture, TEXT("PCGDummyArrayRenderTarget"));
	check(BlackDummyTarget.IsValid());

	return GraphBuilder.RegisterExternalTexture(BlackDummyTarget);
}

#undef LOCTEXT_NAMESPACE
