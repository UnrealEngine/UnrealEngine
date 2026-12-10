// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PCGMeshTerrainSamplerKernel.h"

#include "PCGPointPropertiesTraits.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/PCGMeshTerrainSamplerDataInterface.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Elements/PCGMeshTerrainSampler.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Metadata/PCGMetadataAttribute.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainSamplerKernel)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainSamplerKernel"

namespace UE::MeshPartition
{

void UPCGMeshTerrainSamplerKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	const UPCGMeshTerrainSamplerSettings* Settings = CastChecked<UPCGMeshTerrainSamplerSettings>(GetSettings());

	if (Settings->bOutputChannelUV)
	{
		OutKeys.Emplace(FPCGAttributeIdentifier(Settings->ChannelUVAttributeName), EPCGKernelAttributeType::Float2);
	}

	if (Settings->bOutputSurfaceNormal)
	{
		OutKeys.Emplace(FPCGAttributeIdentifier(Settings->SurfaceNormalAttributeName), EPCGKernelAttributeType::Float3);
	}

	for (const FPCGMeshTerrainSamplerChannel& Channel : Settings->Channels)
	{
		OutKeys.Emplace(FPCGAttributeIdentifier(Channel.OutputAttributeName.IsNone() ? Channel.ChannelName : Channel.OutputAttributeName), EPCGKernelAttributeType::Float);
	}
}

bool UPCGMeshTerrainSamplerKernel::AreKernelSettingsValid(FPCGContext* InContext) const
{
	if (!Super::AreKernelSettingsValid(InContext))
	{
		return false;
	}

	TArray<FPCGKernelAttributeKey> Attributes;
	GetKernelAttributeKeys(Attributes);
	TSet<FName> Names;

	for (const FPCGKernelAttributeKey& Attribute : Attributes)
	{
		const FName Name = Attribute.GetIdentifier().Name;

		if (Name.IsNone() || !FPCGMetadataAttributeBase::IsValidName(Name) || Names.Contains(Name))
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, GetSettings(), LOCTEXT("InvalidAttribute", "Output attributes must have valid, unique names."));
			return false;
		}

		Names.Add(Name);
	}

	const UPCGMeshTerrainSamplerSettings* Settings = CastChecked<UPCGMeshTerrainSamplerSettings>(GetSettings());

	for (const FPCGMeshTerrainSamplerChannel& Channel : Settings->Channels)
	{
		if (Channel.ChannelName.IsNone())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, LOCTEXT("EmptyChannel", "Each requested terrain channel must have a name."));
			return false;
		}
	}

	return true;
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGMeshTerrainSamplerKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshTerrainSamplerKernel::ComputeOutputBindingDataDesc);
	check(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel);

	TSharedPtr<FPCGDataCollectionDesc> Description = FPCGDataCollectionDesc::MakeShared();

	const PCGMeshTerrainSampler::FSamplerLayout Layout = PCGMeshTerrainSampler::ComputeSamplerLayout(InBinding, this, /*bLogErrors=*/false);

	if (Layout.IsEmpty())
	{
		return Description;
	}

	// The data provider reads the tile counts back before data descriptions are computed.
	const int32 NumTilesDataIndex = InBinding->GetFirstInputDataIndex(this, PCGMeshTerrainSampler::NumTilesPinLabel);
	const UPCGRawBufferData* NumTilesData = NumTilesDataIndex != INDEX_NONE ? Cast<UPCGRawBufferData>(InBinding->GetInputDataCollection().TaggedData[NumTilesDataIndex].Data) : nullptr;
	const TConstArrayView<uint32> NumTilesPerSection = NumTilesData ? MakeConstArrayView(NumTilesData->GetConstData()) : TConstArrayView<uint32>();

	// The data provider reports the error when the sample count is out of range, since data descriptions cannot.
	TArray<PCGMeshTerrainSampler::FSampledSection> SampledSections;
	PCGMeshTerrainSampler::GetSampledSections(Layout, NumTilesPerSection, SampledSections);

	if (SampledSections.IsEmpty())
	{
		return Description;
	}

	int32 NumPoints = 0;
	for (const PCGMeshTerrainSampler::FSampledSection& SampledSection : SampledSections)
	{
		NumPoints += SampledSection.NumPoints;
	}

	FPCGDataDesc& Data = Description->GetDataDescriptionsMutable().Emplace_GetRef(EPCGDataType::Point, NumPoints);
	Data.AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Density | EPCGPointNativeProperties::Seed);

	TArray<FPCGKernelAttributeKey> Attributes;
	GetKernelAttributeKeys(Attributes);

	for (const FPCGKernelAttributeKey& Attribute : Attributes)
	{
		Data.AddAttribute(Attribute, InBinding);
	}

	// The points of every section share one data, so it carries the tags of every section that contributes points, as a merge of per-section outputs would.
	for (const PCGMeshTerrainSampler::FSampledSection& SampledSection : SampledSections)
	{
		const int32 InputIndex = Layout.Sections[SampledSection.SectionIndex].InputDataIndex;

		for (const FString& Tag : InBinding->GetInputDataCollection().TaggedData[InputIndex].Tags)
		{
			const int32 StringKey = InBinding->GetStringTable().IndexOfByKey(Tag);

			if (StringKey != INDEX_NONE)
			{
				Data.AddUniqueTagStringKey(StringKey);
			}
		}
	}

	return Description;
}

int UPCGMeshTerrainSamplerKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const TSharedPtr<const FPCGDataCollectionDesc> Description = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, false);
	return Description ? Description->ComputeTotalElementCount() : 0;
}

void UPCGMeshTerrainSamplerKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/true);
	OutPins.Emplace(PCGMeshTerrainSampler::PositionsPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	OutPins.Emplace(PCGMeshTerrainSampler::TileCoordsPinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	OutPins.Emplace(PCGMeshTerrainSampler::NumTilesPinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
}

void UPCGMeshTerrainSamplerKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#if WITH_EDITOR
FString UPCGMeshTerrainSamplerKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	const FStringFormatNamedArguments Defines = { { TEXT("TileSize"), PCGMeshTerrainSampler::TileSize } };
	return FString::Format(*Super::GetCookedSource(InOutContext), Defines);
}

bool UPCGMeshTerrainSamplerKernel::UploadInputPinDataToGPU(FName InPinLabel) const
{
	// The sections and the tile counts are consumed on the CPU by the data provider.
	return InPinLabel == PCGMeshTerrainSampler::PositionsPinLabel || InPinLabel == PCGMeshTerrainSampler::TileCoordsPinLabel;
}

void UPCGMeshTerrainSamplerKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	UPCGMeshTerrainSamplerDataInterface* DataInterface = InOutContext.NewObject_AnyThread<UPCGMeshTerrainSamplerDataInterface>(InObjectOuter);
	DataInterface->SetProducerKernel(this);
	OutDataInterfaces.Add(DataInterface);
}
#endif

}

#undef LOCTEXT_NAMESPACE
