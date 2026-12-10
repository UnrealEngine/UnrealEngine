// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHIResources.h"
#include "RHIGlobals.h"
#include "RHIStaticStates.h"
#include "TextureResource.h"
#include "Containers/Map.h"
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
	PCGMeshTerrainSampler::GetSectionLayoutFunctions(TEXT("MeshTerrain_"), OutFunctions);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_FindSectionAndPointIndex"))
		.AddReturnType(EShaderFundamentalType::Uint, 2) // Section, point index within the section
		.AddParam(EShaderFundamentalType::Uint); // InIndex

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
		.SetName(TEXT("MeshTerrain_GetChannelAttributeId"))
		.AddReturnType(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Uint); // InChannel

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshTerrain_SampleChannel"))
		.AddReturnType(EShaderFundamentalType::Float)
		.AddParam(EShaderFundamentalType::Uint) // InSection
		.AddParam(EShaderFundamentalType::Uint) // InChannel
		.AddParam(EShaderFundamentalType::Float, 2); // InUV
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMeshTerrainSamplerDataInterfaceParameters,)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, ChannelTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, ChannelSampler)
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, PackedSectionInfo)
	SHADER_PARAMETER(uint32, NumChannels)
	SHADER_PARAMETER(uint32, NumSampledSections)
	SHADER_PARAMETER(uint32, SampledSectionsOffset)
	SHADER_PARAMETER(uint32, ChannelAttributesOffset)
	SHADER_PARAMETER(uint32, ChannelSlicesOffset)
	SHADER_PARAMETER(uint32, ChannelResolutionsOffset)
	SHADER_PARAMETER(FVector2f, InvChannelResolution)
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
		"SamplerState {DataInterfaceName}_ChannelSampler;\n"
		"ByteAddressBuffer {DataInterfaceName}_PackedSectionInfo;\n"
		"uint {DataInterfaceName}_NumChannels;\n"
		"uint {DataInterfaceName}_NumSampledSections;\n"
		"uint {DataInterfaceName}_SampledSectionsOffset;\n"
		"uint {DataInterfaceName}_ChannelAttributesOffset;\n"
		"uint {DataInterfaceName}_ChannelSlicesOffset;\n"
		"uint {DataInterfaceName}_ChannelResolutionsOffset;\n"
		"float2 {DataInterfaceName}_InvChannelResolution;\n"
		"int {DataInterfaceName}_ChannelUVAttributeId;\n"
		"int {DataInterfaceName}_SurfaceNormalAttributeId;\n"
		"\n"
		"\n"
		"// Maps an index in the output point buffer back to the section that owns it, and to the point's index within that section.\n"
		"// Sampled sections are stored as (section, first point) pairs in output order, so the owner is the last pair whose first point is at or before Index.\n"
		"uint2 MeshTerrain_FindSectionAndPointIndex_{DataInterfaceName}(uint Index)\n"
		"{\n"
		"	uint Low = 0;\n"
		"	uint High = {DataInterfaceName}_NumSampledSections;\n"
		"	while (High - Low > 1u)\n"
		"	{\n"
		"		const uint Mid = (Low + High) / 2u;\n"
		"		if ({DataInterfaceName}_PackedSectionInfo.Load(({DataInterfaceName}_SampledSectionsOffset + Mid * 2u + 1u) * 4u) <= Index)\n"
		"		{\n"
		"			Low = Mid;\n"
		"		}\n"
		"		else\n"
		"		{\n"
		"			High = Mid;\n"
		"		}\n"
		"	}\n"
		"\n"
		"	const uint2 SampledSection = {DataInterfaceName}_PackedSectionInfo.Load2(({DataInterfaceName}_SampledSectionsOffset + Low * 2u) * 4u);\n"
		"	return uint2(SampledSection.x, Index - SampledSection.y);\n"
		"}\n"
		"\n"
		"int MeshTerrain_GetChannelUVAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_ChannelUVAttributeId; }\n"
		"int MeshTerrain_GetSurfaceNormalAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_SurfaceNormalAttributeId; }\n"
		"uint MeshTerrain_GetNumChannels_{DataInterfaceName}() { return {DataInterfaceName}_NumChannels; }\n"
		"uint MeshTerrain_GetChannelAttributeId_{DataInterfaceName}(uint Channel) { return {DataInterfaceName}_PackedSectionInfo.Load(({DataInterfaceName}_ChannelAttributesOffset + Channel) * 4u); }\n"
		"\n"
		"float MeshTerrain_SampleChannel_{DataInterfaceName}(uint Section, uint Channel, float2 UV)\n"
		"{\n"
		"	const uint Slice = {DataInterfaceName}_PackedSectionInfo.Load(({DataInterfaceName}_ChannelSlicesOffset + Section * {DataInterfaceName}_NumChannels + Channel) * 4u);\n"
		"	if (Slice == 0xffffffffu)\n"
		"	{\n"
		"		return 0.0f;\n"
		"	}\n"
		"\n"
		"	// The section's channels sit in the low corner of their slices. Clamping half a texel inside that region matches clamp addressing on the section's own channel texture.\n"
		"	const float2 Resolution = asfloat({DataInterfaceName}_PackedSectionInfo.Load2(({DataInterfaceName}_ChannelResolutionsOffset + Section * 2u) * 4u));\n"
		"	const float2 CombinedUV = clamp(UV * Resolution, 0.5f, Resolution - 0.5f) * {DataInterfaceName}_InvChannelResolution;\n"
		"	return {DataInterfaceName}_ChannelTexture.SampleLevel({DataInterfaceName}_ChannelSampler, float3(CombinedUV, Slice), 0).r;\n"
		"}\n");
	OutHLSL += Source.Replace(TEXT("{DataInterfaceName}"), *InDataInterfaceName);
	OutHLSL += PCGMeshTerrainSampler::GetSectionLayoutHLSL(TEXT("MeshTerrain_"), InDataInterfaceName, TEXT("PackedSectionInfo"));
}

UComputeDataProvider* UPCGMeshTerrainSamplerDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGMeshTerrainSamplerDataProvider>();
}

void UPCGMeshTerrainSamplerDataProvider::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGMeshTerrainSamplerDataProvider* This = CastChecked<UPCGMeshTerrainSamplerDataProvider>(InThis);

	for (PCGMeshTerrainSampler::FSectionChannels& Channels : This->SectionChannels)
	{
		Collector.AddReferencedObject(Channels.Texture);
	}

	Super::AddReferencedObjects(InThis, Collector);
}

bool UPCGMeshTerrainSamplerDataProvider::InitializeChannels(const FPCGContext* InContext, const UPCGMeshTerrainSamplerSettings* InSettings, AActor* InActor, PCGMeshTerrainSampler::FSectionChannels& OutChannels)
{
	OutChannels.Slices.Init(INDEX_NONE, InSettings->Channels.Num());

	if (InSettings->Channels.IsEmpty())
	{
		return true;
	}

	if (!InActor)
	{
		return false;
	}

	const UMeshPartitionDefinition* Definition = PCGMeshTerrainHelpers::GetMeshPartitionDefinition(InActor);
	const TArray<uint8>* ChannelTable = PCGMeshTerrainHelpers::GetChannelTable(InActor);

	if (!Definition || !ChannelTable)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, InSettings, FText::Format(LOCTEXT("MissingChannelDefinition", "Cannot resolve terrain channels of section '{0}' without a mesh partition definition and section channel table."), FText::FromString(InActor->GetName())));
		return false;
	}

	const TArray<FName> GlobalChannels = Definition->GetChannelNames();
	bool bNeedsTexture = false;

	for (int32 ChannelIndex = 0; ChannelIndex < InSettings->Channels.Num(); ++ChannelIndex)
	{
		const FName ChannelName = InSettings->Channels[ChannelIndex].ChannelName;

		if (!GlobalChannels.Contains(ChannelName))
		{
			PCG_KERNEL_VALIDATION_WARN(InContext, InSettings, FText::Format(LOCTEXT("UnknownChannel", "Terrain channel '{0}' is not defined for section '{1}'; its output attribute will be zero."), FText::FromName(ChannelName), FText::FromString(InActor->GetName())));
		}

		const int32 Slice = PCGMeshTerrainHelpers::ResolveSliceForChannel(ChannelName, GlobalChannels, *ChannelTable);
		OutChannels.Slices[ChannelIndex] = Slice;
		bNeedsTexture |= Slice != INDEX_NONE;
	}

	if (bNeedsTexture)
	{
		OutChannels.Texture = PCGMeshTerrainHelpers::GetChannelTexture(InActor);

		if (!OutChannels.Texture)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, InSettings, FText::Format(LOCTEXT("MissingChannelTexture", "Section '{0}' has active requested channels but no channel texture."), FText::FromString(InActor->GetName())));
			return false;
		}
	}

	return true;
}

void UPCGMeshTerrainSamplerDataProvider::DisableChannels(PCGMeshTerrainSampler::FSectionChannels& InOutChannels)
{
	// Only restore if the flag is still set. If something else explicitly unpinned the texture while we were using it, preserve that intent rather than re-pinning.
	if (InOutChannels.bPinnedMips && InOutChannels.Texture && InOutChannels.Texture->bForceMiplevelsToBeResident)
	{
		InOutChannels.Texture->bForceMiplevelsToBeResident = InOutChannels.bPrevForceMipsResident;
	}

	InOutChannels.bPinnedMips = false;
	InOutChannels.Slices.Init(INDEX_NONE, InOutChannels.Slices.Num());
	InOutChannels.Texture = nullptr;
	InOutChannels.TextureRHI = nullptr;
}

void UPCGMeshTerrainSamplerDataProvider::BuildChannelCopies(const FPCGContext* InContext, const UPCGMeshTerrainSamplerSettings* InSettings)
{
	const int32 NumChannels = InSettings->Channels.Num();
	CombinedSlices.Init(INDEX_NONE, SectionChannels.Num() * NumChannels);
	Data.ChannelCopies.Reset();

	FIntPoint CombinedResolution = FIntPoint(1, 1);
	EPixelFormat CombinedFormat = PF_Unknown;
	bool bWarnedFormatMismatch = false;
	bool bExceededArrayLayers = false;

	for (int32 SectionIndex = 0; SectionIndex < SectionChannels.Num() && !bExceededArrayLayers; ++SectionIndex)
	{
		PCGMeshTerrainSampler::FSectionChannels& Channels = SectionChannels[SectionIndex];

		if (!Channels.TextureRHI)
		{
			continue;
		}

		const FRHITextureDesc& Desc = Channels.TextureRHI->GetDesc();

		// Copies need matching formats. Channel textures are all built in the same format, so this only guards against unexpected content.
		if (CombinedFormat == PF_Unknown)
		{
			CombinedFormat = Desc.Format;
		}
		else if (Desc.Format != CombinedFormat)
		{
			if (!bWarnedFormatMismatch)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, InSettings, LOCTEXT("ChannelFormatMismatch", "Some sections have channel textures in a different format and cannot be sampled together; their channel attributes will be zero."));
				bWarnedFormatMismatch = true;
			}

			DisableChannels(Channels);
			continue;
		}

		for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
		{
			const int32 SourceSlice = Channels.Slices[ChannelIndex];

			if (SourceSlice == INDEX_NONE)
			{
				continue;
			}

			if (Data.ChannelCopies.Num() >= GMaxTextureArrayLayers)
			{
				PCG_KERNEL_VALIDATION_WARN(InContext, InSettings, LOCTEXT("TooManyChannelSlices", "The requested channels of the overlapping sections exceed the GPU texture array limit; the remaining channel attributes will be zero. Request fewer channels or partition the graph onto a smaller grid size."));
				bExceededArrayLayers = true;
				break;
			}

			CombinedSlices[SectionIndex * NumChannels + ChannelIndex] = Data.ChannelCopies.Num();
			Data.ChannelCopies.Add({ Channels.TextureRHI, static_cast<uint32>(SourceSlice), static_cast<uint32>(Data.ChannelCopies.Num()) });
			CombinedResolution = CombinedResolution.ComponentMax(Desc.Extent);
		}
	}

	Data.CombinedChannelResolution = CombinedResolution;
	Data.CombinedChannelFormat = CombinedFormat;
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
	const int32 NumChannels = Settings->Channels.Num();

	// The tile counts size the kernel output, so they must reach the CPU before data descriptions are computed. The tile lists themselves stay on the GPU.
	const int32 NumTilesDataIndex = InBinding->GetFirstInputDataIndex(Kernel, PCGMeshTerrainSampler::NumTilesPinLabel);
	if (NumTilesDataIndex != INDEX_NONE && !InBinding->ReadbackInputDataToCPU(NumTilesDataIndex))
	{
		return false;
	}

	if (!bHasLayout)
	{
		// The analysis kernel already reported why sections cannot be sampled.
		Data.Layout = PCGMeshTerrainSampler::ComputeSamplerLayout(InBinding, Kernel, /*bLogErrors=*/false);
		bHasLayout = true;

		if (Data.Layout.IsEmpty())
		{
			bComplete = true;
			return true;
		}

		const UPCGRawBufferData* NumTilesData = NumTilesDataIndex != INDEX_NONE ? Cast<UPCGRawBufferData>(InBinding->GetInputDataCollection().TaggedData[NumTilesDataIndex].Data) : nullptr;
		const TConstArrayView<uint32> NumTilesPerSection = NumTilesData ? MakeConstArrayView(NumTilesData->GetConstData()) : TConstArrayView<uint32>();

		// The counts were written for the sections the analysis kernel laid out, so a different number means a section became invalid in between. Nothing is sampled then.
		if (NumTilesData && NumTilesPerSection.Num() != Data.Layout.Sections.Num())
		{
			PCG_KERNEL_VALIDATION_WARN(Context, Settings, LOCTEXT("SectionsChanged", "Mesh terrain sections changed while they were being sampled, so no points were generated. Generate again to sample them."));
		}

		// The kernel drops its output in this case, since data descriptions cannot report errors.
		if (!PCGMeshTerrainSampler::GetSampledSections(Data.Layout, NumTilesPerSection, SampledSections))
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("TooManyPoints", "Mesh terrain sample count exceeds the supported range. Reduce density or generation bounds."));
		}

		SectionChannels.SetNum(Data.Layout.Sections.Num());

		for (PCGMeshTerrainSampler::FSectionChannels& Channels : SectionChannels)
		{
			Channels.Slices.Init(INDEX_NONE, NumChannels);
		}
	}

	if (!bChannelsInitialized)
	{
		for (const PCGMeshTerrainSampler::FSampledSection& SampledSection : SampledSections)
		{
			const int32 InputIndex = Data.Layout.Sections[SampledSection.SectionIndex].InputDataIndex;
			const UPCGMeshTerrainSectionData* Section = Cast<UPCGMeshTerrainSectionData>(InBinding->GetInputDataCollection().TaggedData[InputIndex].Data);
			PCGMeshTerrainSampler::FSectionChannels& Channels = SectionChannels[SampledSection.SectionIndex];

			if (!InitializeChannels(Context, Settings, Section ? Section->GetSectionActor() : nullptr, Channels))
			{
				DisableChannels(Channels);
			}
		}

		bChannelsInitialized = true;
	}

	bool bAllTexturesReady = true;

	for (PCGMeshTerrainSampler::FSectionChannels& Channels : SectionChannels)
	{
		UTexture* Texture = Channels.Texture.Get();

		if (!Texture || Channels.TextureRHI)
		{
			continue;
		}

		// The sampler reads mip 0, so pin every mip resident until the compute graph has dispatched. The saved value is restored when the channels are disabled or transient resources are released.
		if (!Channels.bPinnedMips)
		{
			Channels.bPrevForceMipsResident = Texture->bForceMiplevelsToBeResident;
			Texture->bForceMiplevelsToBeResident = true;
			Channels.bPinnedMips = true;
		}

		if (!PCGMeshTerrainHelpers::IsTextureFullyStreamedIn(Texture))
		{
			bAllTexturesReady = false;
			continue;
		}

		Channels.TextureRHI = Texture->GetResource()->GetTextureRHI();
		if (!Channels.TextureRHI || Channels.TextureRHI->GetDesc().Dimension != ETextureDimension::Texture2DArray
			|| Channels.Slices.ContainsByPredicate([&Channels](int32 Slice)
			{
				return Slice != INDEX_NONE && Slice >= Channels.TextureRHI->GetDesc().ArraySize;
			}))
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("InvalidChannelTexture", "The channel texture array '{0}' does not contain the requested channel slices."), FText::FromName(Texture->GetFName())));
			DisableChannels(Channels);
		}
	}

	if (!bAllTexturesReady)
	{
		return false;
	}

	BuildChannelCopies(Context, Settings);

	// Every copy takes a slice as large as the largest channel texture, so many sections or channels can outgrow GPU memory. Without a sampled section the graph does not run.
	if (!Data.ChannelCopies.IsEmpty())
	{
		const uint64 CombinedChannelBytes = GPixelFormats[Data.CombinedChannelFormat].Get2DImageSizeInBytes(Data.CombinedChannelResolution.X, Data.CombinedChannelResolution.Y) * Data.ChannelCopies.Num();

		if (PCGComputeHelpers::IsBufferSizeTooLarge(CombinedChannelBytes, /*bInLogError=*/false))
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, LOCTEXT("ChannelsTooLarge", "The requested channels of the overlapping mesh terrain sections need more GPU memory than is available. Request fewer channels or partition the graph onto a smaller grid size."));
			Data.ChannelCopies.Reset();
			SampledSections.Reset();
		}
	}

	bComplete = true;
	return true;
}

bool UPCGMeshTerrainSamplerDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	if (!bHasLayout || Data.Layout.IsEmpty())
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

	// The kernel computes its output description from the same tile counts, a single point data for all sampled sections.
	if (!ensure(Description->GetDataDescriptions().Num() == 1))
	{
		return true;
	}

	// Every point data has the same attributes, so their IDs can be taken from the first.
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

	Data.ChannelUVAttributeId = Settings->bOutputChannelUV ? GetAttributeId(Settings->ChannelUVAttributeName) : INDEX_NONE;
	Data.SurfaceNormalAttributeId = Settings->bOutputSurfaceNormal ? GetAttributeId(Settings->SurfaceNormalAttributeName) : INDEX_NONE;

	TArray<int32> ChannelIndices;
	TArray<int32> ChannelAttributeIds;

	for (int32 ChannelIndex = 0; ChannelIndex < Settings->Channels.Num(); ++ChannelIndex)
	{
		const FPCGMeshTerrainSamplerChannel& Channel = Settings->Channels[ChannelIndex];
		const int32 AttributeId = GetAttributeId(Channel.OutputAttributeName.IsNone() ? Channel.ChannelName : Channel.OutputAttributeName);
		// The kernel declares an attribute for every channel, so the output description should always contain it.
		if (!ensure(AttributeId != INDEX_NONE))
		{
			continue;
		}

		ChannelIndices.Add(ChannelIndex);
		ChannelAttributeIds.Add(AttributeId);
	}

	const int32 NumSettingsChannels = Settings->Channels.Num();
	TArray<uint32>& PackedSectionInfo = Data.PackedSectionInfo;
	PackedSectionInfo = PCGMeshTerrainSampler::PackSectionLayouts(Data.Layout);

	Data.NumSampledSections = static_cast<uint32>(SampledSections.Num());
	Data.SampledSectionsOffset = static_cast<uint32>(PackedSectionInfo.Num());
	uint32 FirstPoint = 0;
	for (const PCGMeshTerrainSampler::FSampledSection& SampledSection : SampledSections)
	{
		PackedSectionInfo.Add(static_cast<uint32>(SampledSection.SectionIndex));
		PackedSectionInfo.Add(FirstPoint);
		FirstPoint += static_cast<uint32>(SampledSection.NumPoints);
	}

	Data.ChannelAttributesOffset = static_cast<uint32>(PackedSectionInfo.Num());
	for (const int32 AttributeId : ChannelAttributeIds)
	{
		PackedSectionInfo.Add(static_cast<uint32>(AttributeId));
	}

	Data.NumChannels = static_cast<uint32>(ChannelIndices.Num());
	Data.ChannelSlicesOffset = static_cast<uint32>(PackedSectionInfo.Num());
	for (int32 SectionIndex = 0; SectionIndex < SectionChannels.Num(); ++SectionIndex)
	{
		for (const int32 ChannelIndex : ChannelIndices)
		{
			const int32 CombinedSlice = CombinedSlices.IsValidIndex(SectionIndex * NumSettingsChannels + ChannelIndex) ? CombinedSlices[SectionIndex * NumSettingsChannels + ChannelIndex] : INDEX_NONE;
			PackedSectionInfo.Add(CombinedSlice != INDEX_NONE ? static_cast<uint32>(CombinedSlice) : 0xffffffffu);
		}
	}

	Data.ChannelResolutionsOffset = static_cast<uint32>(PackedSectionInfo.Num());
	for (const PCGMeshTerrainSampler::FSectionChannels& Channels : SectionChannels)
	{
		const FIntPoint Extent = Channels.TextureRHI ? Channels.TextureRHI->GetDesc().Extent : FIntPoint(1, 1);
		PackedSectionInfo.Add(FMath::AsUInt(static_cast<float>(Extent.X)));
		PackedSectionInfo.Add(FMath::AsUInt(static_cast<float>(Extent.Y)));
	}

	return true;
}

bool UPCGMeshTerrainSamplerDataProvider::ShouldExecute(const UPCGDataBinding* InBinding) const
{
	// Without a sampled section the kernel has no output, and with an empty layout its tile coordinates input was never written, so the graph must not run.
	return !SampledSections.IsEmpty();
}

FComputeDataProviderRenderProxy* UPCGMeshTerrainSamplerDataProvider::GetRenderProxy()
{
	return new FPCGMeshTerrainSamplerDataProviderProxy(*this);
}

void UPCGMeshTerrainSamplerDataProvider::ReleaseTransientResources(const TCHAR* InReason)
{
	for (PCGMeshTerrainSampler::FSectionChannels& Channels : SectionChannels)
	{
		DisableChannels(Channels);
	}

	Data = {};
	SampledSections.Reset();
	SectionChannels.Reset();
	CombinedSlices.Reset();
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
{
}

bool FPCGMeshTerrainSamplerDataProviderProxy::IsValid(const FValidationData& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGMeshTerrainSamplerDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, const FAllocationData& InAllocationData)
{
	if (!Data.ChannelCopies.IsEmpty())
	{
		// Regions outside each copy are never written, and the shader never reads them since it clamps to the copied region.
		const FRDGTextureDesc Desc = FRDGTextureDesc::Create2DArray(Data.CombinedChannelResolution, Data.CombinedChannelFormat, FClearValueBinding::None, TexCreate_ShaderResource, Data.ChannelCopies.Num());
		ChannelTextureRDG = GraphBuilder.CreateTexture(Desc, TEXT("PCGMeshTerrainSampler.Channels"));

		RDG_EVENT_SCOPE(GraphBuilder, "PCGMeshTerrainCombineChannels");

		// Sections usually contribute several channels from the same texture, which must only be registered once.
		TMap<FRHITexture*, FRDGTextureRef> SourceTextures;

		for (const PCGMeshTerrainSampler::FChannelCopy& Copy : Data.ChannelCopies)
		{
			FRDGTextureRef& Source = SourceTextures.FindOrAdd(Copy.Source.GetReference());
			if (!Source)
			{
				Source = RegisterExternalTexture(GraphBuilder, Copy.Source.GetReference(), TEXT("PCGMeshTerrainSampler.SectionChannels"));
			}

			FRHICopyTextureInfo CopyInfo;
			CopyInfo.Size = FIntVector(Copy.Source->GetDesc().Extent.X, Copy.Source->GetDesc().Extent.Y, 1);
			CopyInfo.SourceSliceIndex = Copy.SourceSlice;
			CopyInfo.DestSliceIndex = Copy.DestSlice;
			CopyInfo.NumSlices = 1;
			AddCopyTexturePass(GraphBuilder, Source, ChannelTextureRDG, CopyInfo);
		}
	}
	else
	{
		ChannelTextureRDG = GSystemTextures.GetBlackArrayDummy(GraphBuilder);
	}

	const uint32 Dummy[] = { 0u };
	const TConstArrayView<uint32> PackedSectionInfo = Data.PackedSectionInfo.IsEmpty() ? MakeConstArrayView(Dummy) : MakeConstArrayView(Data.PackedSectionInfo);
	PackedSectionInfoSRV = GraphBuilder.CreateSRV(CreateByteAddressBuffer(GraphBuilder, TEXT("PCGMeshTerrainSampler.PackedSectionInfo"), PackedSectionInfo));
}

void FPCGMeshTerrainSamplerDataProviderProxy::GatherDispatchData(const FDispatchData& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	const FVector2f InvChannelResolution(1.0f / Data.CombinedChannelResolution.X, 1.0f / Data.CombinedChannelResolution.Y);

	for (FParameters& Parameters : ParameterArray)
	{
		Parameters.ChannelTexture = ChannelTextureRDG;
		Parameters.ChannelSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters.PackedSectionInfo = PackedSectionInfoSRV;
		Parameters.NumChannels = Data.NumChannels;
		Parameters.NumSampledSections = Data.NumSampledSections;
		Parameters.SampledSectionsOffset = Data.SampledSectionsOffset;
		Parameters.ChannelAttributesOffset = Data.ChannelAttributesOffset;
		Parameters.ChannelSlicesOffset = Data.ChannelSlicesOffset;
		Parameters.ChannelResolutionsOffset = Data.ChannelResolutionsOffset;
		Parameters.InvChannelResolution = InvChannelResolution;
		Parameters.ChannelUVAttributeId = Data.ChannelUVAttributeId;
		Parameters.SurfaceNormalAttributeId = Data.SurfaceNormalAttributeId;
	}
}

}

#undef LOCTEXT_NAMESPACE
