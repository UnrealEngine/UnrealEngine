// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGMeshTerrainSamplerDataInterface.h"

#include "Elements/PCGMeshTerrainSampler.h"
#include "Compute/PCGDataBinding.h"

#include "PCGContext.h"
#include "PCGMeshTerrainHelpers.h"
#include "PCGPin.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGMeshTerrainSectionData.h"

#include "MeshPartitionDefinition.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "TextureResource.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"

#include "ShaderCompilerCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "SystemTextures.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainSamplerDataInterface)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainSamplerDataInterface"

namespace UE::MeshPartition
{

const TCHAR* UPCGMeshTerrainSamplerDataInterface::GetClassName() const
{
	return TEXT("PCGMeshTerrainSampler");
}

void UPCGMeshTerrainSamplerDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetLocalToWorld"))
		.AddReturnType(EShaderFundamentalType::Float, 4, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetResolution"))
		.AddReturnType(EShaderFundamentalType::Int, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetPointsPerTile"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetCandidatesPerTile"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetSectionSeed"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetChannelUVAttributeId"))
		.AddReturnType(EShaderFundamentalType::Int);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetSurfaceNormalAttributeId"))
		.AddReturnType(EShaderFundamentalType::Int);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetNumChannels"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_GetChannel"))
		.AddReturnType(EShaderFundamentalType::Uint, 2)
		.AddParam(EShaderFundamentalType::Uint); // InIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_SampleChannel"))
		.AddReturnType(EShaderFundamentalType::Float)
		.AddParam(EShaderFundamentalType::Float, 2) // InUV
		.AddParam(EShaderFundamentalType::Uint); // InSlice
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMeshTerrainSamplerDataInterfaceParameters,)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, ChannelTexture)
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, ChannelAttributes)
	SHADER_PARAMETER_SAMPLER(SamplerState, ChannelSampler)
	SHADER_PARAMETER(uint32, NumChannels)
	SHADER_PARAMETER(FMatrix44f, LocalToWorld)
	SHADER_PARAMETER(FIntPoint, Resolution)
	SHADER_PARAMETER(float, PointsPerTile)
	SHADER_PARAMETER(uint32, CandidatesPerTile)
	SHADER_PARAMETER(uint32, SectionSeed)
	SHADER_PARAMETER(int32, ChannelUVAttributeId)
	SHADER_PARAMETER(int32, SurfaceNormalAttributeId)
END_SHADER_PARAMETER_STRUCT()

void UPCGMeshTerrainSamplerDataInterface::GetShaderParameters(const TCHAR* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGMeshTerrainSamplerDataInterfaceParameters>(UID);
}

void UPCGMeshTerrainSamplerDataInterface::GetHLSL(FString& OutHLSL, const FString& InDataInterfaceName) const
{
	const FString Source = TEXT(
		"Texture2DArray<float4> {DataInterfaceName}_ChannelTexture;\n"
		"ByteAddressBuffer {DataInterfaceName}_ChannelAttributes;\n"
		"SamplerState {DataInterfaceName}_ChannelSampler;\n"
		"uint {DataInterfaceName}_NumChannels;\n"
		"float4x4 {DataInterfaceName}_LocalToWorld;\n"
		"int2 {DataInterfaceName}_Resolution;\n"
		"float {DataInterfaceName}_PointsPerTile;\n"
		"uint {DataInterfaceName}_CandidatesPerTile;\n"
		"uint {DataInterfaceName}_SectionSeed;\n"
		"int {DataInterfaceName}_ChannelUVAttributeId;\n"
		"int {DataInterfaceName}_SurfaceNormalAttributeId;\n"
		"\n"
		"float4x4 MeshTerrain_GetLocalToWorld_{DataInterfaceName}() { return {DataInterfaceName}_LocalToWorld; }\n"
		"int2 MeshTerrain_GetResolution_{DataInterfaceName}() { return {DataInterfaceName}_Resolution; }\n"
		"float MeshTerrain_GetPointsPerTile_{DataInterfaceName}() { return {DataInterfaceName}_PointsPerTile; }\n"
		"uint MeshTerrain_GetCandidatesPerTile_{DataInterfaceName}() { return {DataInterfaceName}_CandidatesPerTile; }\n"
		"uint MeshTerrain_GetSectionSeed_{DataInterfaceName}() { return {DataInterfaceName}_SectionSeed; }\n"
		"int MeshTerrain_GetChannelUVAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_ChannelUVAttributeId; }\n"
		"int MeshTerrain_GetSurfaceNormalAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_SurfaceNormalAttributeId; }\n"
		"\n"
		"uint MeshTerrain_GetNumChannels_{DataInterfaceName}() { return {DataInterfaceName}_NumChannels; }\n"
		"uint2 MeshTerrain_GetChannel_{DataInterfaceName}(uint Index) { return {DataInterfaceName}_ChannelAttributes.Load2(Index * 8u); }\n"
		"float MeshTerrain_SampleChannel_{DataInterfaceName}(float2 UV, uint Slice) { return {DataInterfaceName}_ChannelTexture.SampleLevel({DataInterfaceName}_ChannelSampler, float3(UV, Slice), 0).r; }\n");
	OutHLSL += Source.Replace(TEXT("{DataInterfaceName}"), *InDataInterfaceName);
}

UComputeDataProvider* UPCGMeshTerrainSamplerDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGMeshTerrainSamplerDataProvider>();
}

void UPCGMeshTerrainSamplerDataProvider::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGMeshTerrainSamplerDataProvider* This = CastChecked<UPCGMeshTerrainSamplerDataProvider>(InThis);
	Collector.AddReferencedObject(This->ChannelTexture);
	Super::AddReferencedObjects(InThis, Collector);
}

bool UPCGMeshTerrainSamplerDataProvider::InitializeChannels(const FPCGContext* Context, const UPCGMeshTerrainSamplerSettings* Settings, AActor* Actor)
{
	if (Settings->Channels.IsEmpty())
	{
		return true;
	}

	const UMeshPartitionDefinition* Definition = PCGMeshTerrainHelpers::GetMeshPartitionDefinition(Actor);
	const TArray<uint8>* ChannelTable = PCGMeshTerrainHelpers::GetChannelTable(Actor);

	if (!Definition || !ChannelTable)
	{
		PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("MissingChannelDefinition", "Cannot resolve terrain channels without a mesh partition definition and section channel table."));
		return false;
	}

	const TArray<FName> GlobalChannels = Definition->GetChannelNames();
	bool bNeedsTexture = false;

	for (const FPCGMeshTerrainSamplerChannel& Channel : Settings->Channels)
	{
		if (!GlobalChannels.Contains(Channel.ChannelName))
		{
			PCG_KERNEL_VALIDATION_WARN(Context, Settings, FText::Format(LOCTEXT("UnknownChannel", "Terrain channel '{0}' is not defined for section '{1}'; its output attribute will be zero."), FText::FromName(Channel.ChannelName), FText::FromString(Actor->GetName())));
		}

		const int32 Slice = PCGMeshTerrainHelpers::ResolveSliceForChannel(Channel.ChannelName, GlobalChannels, *ChannelTable);
		ChannelSlices.Add(Slice);
		bNeedsTexture |= Slice != INDEX_NONE;
	}

	if (bNeedsTexture)
	{
		ChannelTexture = PCGMeshTerrainHelpers::GetChannelTexture(Actor);

		if (!ChannelTexture)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("MissingChannelTexture", "The section has active requested channels but no channel texture."));
			return false;
		}
	}

	return true;
}

void UPCGMeshTerrainSamplerDataProvider::DisableChannels(int32 NumChannels)
{
	// Only restore if the flag is still set. If something else explicitly unpinned the texture while we were using it, preserve that intent rather than re-pinning.
	if (bPinnedChannelMips && ChannelTexture && ChannelTexture->bForceMiplevelsToBeResident)
	{
		ChannelTexture->bForceMiplevelsToBeResident = bPrevChannelForceMipsResident;
	}

	bPinnedChannelMips = false;
	ChannelSlices.Init(INDEX_NONE, NumChannels);
	ChannelTexture = nullptr;
	ChannelTextureRHI = nullptr;
}

bool UPCGMeshTerrainSamplerDataProvider::PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding)
{
	if (bComplete)
	{
		return true;
	}

	const UPCGComputeKernel* Kernel = GetProducerKernel();
	const UPCGMeshTerrainSamplerSettings* Settings = CastChecked<UPCGMeshTerrainSamplerSettings>(Kernel->GetSettings());
	FPCGContext::FSharedContext<FPCGContext> SharedContext(InBinding->GetContextHandle());
	const FPCGContext* Context = SharedContext.Get();

	// The tile count sizes the kernel output, so it must reach the CPU before data descriptions are computed. The tile list itself stays on the GPU.
	const int32 NumTilesDataIndex = InBinding->GetFirstInputDataIndex(Kernel, PCGMeshTerrainSampler::NumTilesPinLabel);
	if (NumTilesDataIndex != INDEX_NONE && !InBinding->ReadbackInputDataToCPU(NumTilesDataIndex))
	{
		return false;
	}

	const TArray<int32> InputIndices = InBinding->GetPinInputDataIndices(Kernel, PCGPinConstants::DefaultInputLabel);
	const UPCGMeshTerrainSectionData* Section = InputIndices.Num() == 1 ? Cast<UPCGMeshTerrainSectionData>(InBinding->GetInputDataCollection().TaggedData[InputIndices[0]].Data) : nullptr;
	AActor* Actor = Section ? Section->GetSectionActor() : nullptr;

	if (!bHasLayout)
	{
		// The analysis kernel already reported why a section cannot be sampled.
		const TOptional<PCGMeshTerrainSampler::FSectionLayout> Layout = PCGMeshTerrainSampler::ComputeSectionLayout(InBinding, Kernel, /*bLogErrors=*/false);

		if (!Layout)
		{
			bComplete = true;
			return true;
		}

		Data.Layout = *Layout;
		bHasLayout = true;

		const UPCGRawBufferData* NumTilesData = NumTilesDataIndex != INDEX_NONE ? Cast<UPCGRawBufferData>(InBinding->GetInputDataCollection().TaggedData[NumTilesDataIndex].Data) : nullptr;
		const uint64 NumSelectedTiles = NumTilesData && NumTilesData->GetNumUint32s() > 0 ? NumTilesData->GetConstData()[0] : 0;

		// The kernel drops its output in this case, since data descriptions cannot report errors.
		if (NumSelectedTiles * Layout->CandidatesPerTile > MAX_int32)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("TooManyPoints", "Mesh terrain sample count exceeds the supported range. Reduce density or generation bounds."));
		}
	}

	if (!bChannelsInitialized)
	{
		if (!InitializeChannels(Context, Settings, Actor))
		{
			DisableChannels(Settings->Channels.Num());
		}

		bChannelsInitialized = true;
	}

	if (UTexture* Texture = ChannelTexture.Get())
	{
		// The sampler reads mip 0, so pin every mip resident until the compute graph has dispatched. The saved value is restored when the channels are disabled or transient resources are released.
		if (!bPinnedChannelMips)
		{
			bPrevChannelForceMipsResident = Texture->bForceMiplevelsToBeResident;
			Texture->bForceMiplevelsToBeResident = true;
			bPinnedChannelMips = true;
		}

		if (!PCGMeshTerrainHelpers::IsTextureFullyStreamedIn(Texture))
		{
			return false;
		}

		ChannelTextureRHI = Texture->GetResource()->GetTextureRHI();
		if (!ChannelTextureRHI || ChannelTextureRHI->GetDesc().Dimension != ETextureDimension::Texture2DArray
			|| ChannelSlices.ContainsByPredicate([this](int32 Slice)
			{
				return Slice != INDEX_NONE && Slice >= ChannelTextureRHI->GetDesc().ArraySize;
			}))
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("InvalidChannelTexture", "The section channel texture array does not contain the requested channel slices."));
			DisableChannels(Settings->Channels.Num());
		}
	}

	bComplete = true;
	return true;
}

bool UPCGMeshTerrainSamplerDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	if (!bHasLayout)
	{
		return true;
	}
	const UPCGComputeKernel* Kernel = GetProducerKernel();
	const UPCGMeshTerrainSamplerSettings* Settings = CastChecked<UPCGMeshTerrainSamplerSettings>(Kernel->GetSettings());
	const TSharedPtr<const FPCGDataCollectionDesc> Description = InBinding->GetCachedKernelPinDataDesc(Kernel, PCGPinConstants::DefaultOutputLabel, false);

	if (!Description || Description->GetDataDescriptions().IsEmpty())
	{
		return true;
	}

	check(Description->GetDataDescriptions().Num() == 1);

	const FPCGDataDesc& PointDescription = Description->GetDataDescriptions()[0];

	auto GetAttributeId = [&PointDescription](FName Name) -> int32
	{
		for (const FPCGKernelAttributeDesc& Attribute : PointDescription.GetAttributeDescriptions())
		{
			if (Attribute.GetAttributeKey().GetIdentifier().Name == Name)
			{
				return Attribute.GetAttributeId();
			}
		}
		return INDEX_NONE;
	};

	Data.ChannelAttributes.Reset();
	Data.ChannelUVAttributeId = Settings->bOutputChannelUV ? GetAttributeId(Settings->ChannelUVAttributeName) : INDEX_NONE;
	Data.SurfaceNormalAttributeId = Settings->bOutputSurfaceNormal ? GetAttributeId(Settings->SurfaceNormalAttributeName) : INDEX_NONE;

	for (int32 ChannelIndex = 0; ChannelIndex < Settings->Channels.Num(); ++ChannelIndex)
	{
		const FPCGMeshTerrainSamplerChannel& Channel = Settings->Channels[ChannelIndex];
		const int32 AttributeId = GetAttributeId(Channel.OutputAttributeName.IsNone() ? Channel.ChannelName : Channel.OutputAttributeName);
		// The kernel declares an attribute for every channel, so the output description should always contain it.
		if (!ensure(AttributeId != INDEX_NONE))
		{
			continue;
		}

		Data.ChannelAttributes.Add(static_cast<uint32>(ChannelSlices[ChannelIndex]));
		Data.ChannelAttributes.Add(static_cast<uint32>(AttributeId));
	}

	return true;
}

FComputeDataProviderRenderProxy* UPCGMeshTerrainSamplerDataProvider::GetRenderProxy()
{
	return new FPCGMeshTerrainSamplerDataProviderProxy(*this);
}

void UPCGMeshTerrainSamplerDataProvider::ReleaseTransientResources(const TCHAR* InReason)
{
	DisableChannels(/*NumChannels=*/0);
	Data = {};
	bHasLayout = false;
	bChannelsInitialized = false;
	bComplete = false;
}

void UPCGMeshTerrainSamplerDataProvider::Reset()
{
	ReleaseTransientResources();
	Super::Reset();
}

void UPCGMeshTerrainSamplerDataProvider::BeginDestroy()
{
	ReleaseTransientResources();
	Super::BeginDestroy();
}

FPCGMeshTerrainSamplerDataProviderProxy::FPCGMeshTerrainSamplerDataProviderProxy(const UPCGMeshTerrainSamplerDataProvider& Provider)
	: Data(Provider.Data)
	, ChannelTexture(Provider.ChannelTextureRHI)
{
}

bool FPCGMeshTerrainSamplerDataProviderProxy::IsValid(const FValidationData& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGMeshTerrainSamplerDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, const FAllocationData& InAllocationData)
{
	ChannelTextureRDG = ChannelTexture ? RegisterExternalTexture(GraphBuilder, ChannelTexture.GetReference(), TEXT("PCGMeshTerrainSampler.Channels")) : GSystemTextures.GetBlackArrayDummy(GraphBuilder);

	const uint32 Dummy[] = { 0u, 0u };
	const TConstArrayView<uint32> Attributes = Data.ChannelAttributes.IsEmpty() ? MakeConstArrayView(Dummy) : MakeConstArrayView(Data.ChannelAttributes);
	ChannelAttributesSRV = GraphBuilder.CreateSRV(CreateByteAddressBuffer(GraphBuilder, TEXT("PCGMeshTerrainSampler.ChannelAttributes"), Attributes));
}

void FPCGMeshTerrainSamplerDataProviderProxy::GatherDispatchData(const FDispatchData& InDispatchData)
{
	const PCGMeshTerrainSampler::FSectionLayout& Layout = Data.Layout;
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);

	for (FParameters& Parameters : ParameterArray)
	{
		Parameters.ChannelTexture = ChannelTextureRDG;
		Parameters.ChannelAttributes = ChannelAttributesSRV;
		Parameters.ChannelSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters.NumChannels = Data.ChannelAttributes.Num() / 2;
		Parameters.LocalToWorld = Layout.LocalToWorld;
		Parameters.Resolution = Layout.Resolution;
		Parameters.PointsPerTile = Layout.PointsPerTile;
		Parameters.CandidatesPerTile = Layout.CandidatesPerTile;
		Parameters.SectionSeed = Layout.SectionSeed;
		Parameters.ChannelUVAttributeId = Data.ChannelUVAttributeId;
		Parameters.SurfaceNormalAttributeId = Data.SurfaceNormalAttributeId;
	}
}

}

#undef LOCTEXT_NAMESPACE
