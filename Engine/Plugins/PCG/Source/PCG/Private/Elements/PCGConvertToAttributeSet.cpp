// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGConvertToAttributeSet.h"

#include "PCGContext.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Helpers/PCGTagHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGConvertToAttributeSet)

#if WITH_EDITOR
bool UPCGConvertToAttributeSetSettings::GetCompactNodeIcon(FName& OutCompactNodeIcon) const
{
	OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
	return true;
}
#endif

TArray<FPCGPinProperties> UPCGConvertToAttributeSetSettings::InputPinProperties() const
{
	return Super::DefaultPointInputPinProperties();
}

TArray<FPCGPinProperties> UPCGConvertToAttributeSetSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);

	return PinProperties;
}

FPCGElementPtr UPCGConvertToAttributeSetSettings::CreateElement() const
{
	return MakeShared<FPCGConvertToAttributeSetElement>();
}

bool FPCGConvertToAttributeSetElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGConvertToAttributeSetElement::Execute);
	check(Context);

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	for (const FPCGTaggedData& Input : Inputs)
	{
		if (Cast<UPCGBasePointData>(Input.Data) == nullptr)
		{
			continue;
		}

		const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(Input.Data);
		const UPCGMetadata* SourceMetadata = PointData->Metadata;
		check(SourceMetadata);

		// Note: this is very similar in idea to UPCGPointData::Flatten
		if (SourceMetadata->GetAttributeCount() == 0 || PointData->GetNumPoints() == 0)
		{
			continue;
		}

		UPCGParamData* ParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
		UPCGMetadata* Metadata = ParamData->MutableMetadata();

		check(Metadata);

		// Copy all the global metadata, if it exists.
		if (const FPCGMetadataDomain* SourceGlobalDomain = SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Data))
		{
			FPCGMetadataDomain* GlobalDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Data);
			check(GlobalDomain);
			GlobalDomain->InitializeAsCopy(SourceGlobalDomain);
		}

		// Then copy all the elements, if it exists.
		if (const FPCGMetadataDomain* SourceElementsDomain = SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements))
		{
			// Gather all the keys to copy over.
			TArray<PCGMetadataEntryKey> EntryKeys;

			const TConstPCGValueRange<int64> MetadataEntryRange = PointData->GetConstMetadataEntryValueRange();
			check(PointData->GetNumPoints() == MetadataEntryRange.Num());
			EntryKeys.Reserve(MetadataEntryRange.Num());
			Algo::Transform(MetadataEntryRange, EntryKeys, [](int64 EntryKey) -> PCGMetadataEntryKey { return EntryKey; });

			FPCGMetadataDomain* ElementsDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
			check(ElementsDomain);
			ElementsDomain->InitializeAsCopy(SourceElementsDomain, &EntryKeys);
		}
		
		FPCGTaggedData& Output = Outputs.Emplace_GetRef(Input);
		Output.Data = ParamData;
	}

	return true;
}

TArray<FPCGPinProperties> UPCGTagsToAttributeSetSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);

	return PinProperties;
}

FPCGElementPtr UPCGTagsToAttributeSetSettings::CreateElement() const
{
	return MakeShared<FPCGTagsToAttributeSetElement>();
}

bool FPCGTagsToAttributeSetElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTagsToAttributeSetElement::Execute);
	check(Context);

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	for (const FPCGTaggedData& Input : Inputs)
	{
		if (!Input.Data)
		{
			continue;
		}

		UPCGParamData* ParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
		check(ParamData && ParamData->Metadata);

		FPCGTaggedData& Output = Outputs.Emplace_GetRef(Input);
		Output.Data = ParamData;

		PCGMetadataEntryKey EntryKey = ParamData->Metadata->AddEntry();

		for (const FString& DataTag : Input.Tags)
		{
			PCG::Private::SetAttributeFromTag(DataTag, ParamData->Metadata, EntryKey, PCG::Private::ESetAttributeFromTagFlags::CreateAttribute);
		}
	}

	return true;
}