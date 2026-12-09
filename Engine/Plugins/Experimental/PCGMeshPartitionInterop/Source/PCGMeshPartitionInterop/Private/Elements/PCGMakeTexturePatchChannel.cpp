// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMakeTexturePatchChannel.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "Data/PCGTextureData.h"
#include "Helpers/PCGMetadataHelpers.h"
#include "Utils/PCGLogErrors.h"
#include "Utils/PCGPreconfiguration.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMakeTexturePatchChannel)

#define LOCTEXT_NAMESPACE "PCGMakeTexturePatchChannel"

namespace UE::MeshPartition
{

UPCGMakeTexturePatchChannelSettings::UPCGMakeTexturePatchChannelSettings()
{
	Params = PCGTexturePatchChannel::MakeDefaultParams(ChannelType);
}

#if WITH_EDITOR
void UPCGMakeTexturePatchChannelSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMakeTexturePatchChannelSettings, ChannelType))
	{
		PCGTexturePatchChannel::ApplyChannelTypeChangeToEncoding(ChannelType, Params);
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

FText UPCGMakeTexturePatchChannelSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Make Texture Patch Channel");
}

FText UPCGMakeTexturePatchChannelSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Wraps each input texture (asset, render target or GPU texture) with the settings of the texture patch channel it drives "
		"(height, or a named weight channel). Feed the result to the 'Channels' pin of a Mesh Partition Texture Patch Instance Spawner.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGMakeTexturePatchChannelSettings::GetPreconfiguredInfo() const
{
	return FPCGPreConfiguredSettingsInfo::PopulateFromEnum<EPCGTexturePatchChannelType>({}, FTextFormat(LOCTEXT("PreconfiguredFormat", "Make Texture Patch {0} Channel")));
}
#endif // WITH_EDITOR

FString UPCGMakeTexturePatchChannelSettings::GetAdditionalTitleInformation() const
{
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGMakeTexturePatchChannelSettings, ChannelType)))
	{
		return FString();
	}

	if (ChannelType == EPCGTexturePatchChannelType::Height)
	{
		return TEXT("Height");
	}

	return IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGMakeTexturePatchChannelSettings, WeightChannelName))
		? FString(TEXT("Weight"))
		: FString::Printf(TEXT("Weight: %s"), *WeightChannelName.ToString());
}

void UPCGMakeTexturePatchChannelSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfigureInfo)
{
	if (const UEnum* ChannelTypeEnum = StaticEnum<EPCGTexturePatchChannelType>())
	{
		if (ChannelTypeEnum->IsValidEnumValue(PreconfigureInfo.PreconfiguredIndex))
		{
			ChannelType = static_cast<EPCGTexturePatchChannelType>(PreconfigureInfo.PreconfiguredIndex);
			Params = PCGTexturePatchChannel::MakeDefaultParams(ChannelType);
		}
	}
}

TArray<FPCGPinProperties> UPCGMakeTexturePatchChannelSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoTexture2DSingleBase::AsId(), /*bInAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("InputTooltip", "Textures (assets, render targets or GPU textures). Each one produces a texture patch channel."));
	Pin.SetRequiredPin();
	return Properties;
}

TArray<FPCGPinProperties> UPCGMakeTexturePatchChannelSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Emplace(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoTexturePatchChannel::AsId());
	return Properties;
}

FPCGElementPtr UPCGMakeTexturePatchChannelSettings::CreateElement() const
{
	return MakeShared<FPCGMakeTexturePatchChannelElement>();
}

bool FPCGMakeTexturePatchChannelElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMakeTexturePatchChannelElement::ExecuteInternal);

	check(InContext);

	const UPCGMakeTexturePatchChannelSettings* Settings = InContext->GetInputSettings<UPCGMakeTexturePatchChannelSettings>();
	check(Settings);

	if (Settings->ChannelType == EPCGTexturePatchChannelType::Weight && Settings->WeightChannelName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("MissingWeightChannelName", "Weight channels require a weight channel name."), InContext);
		return true;
	}

	// Overrides bypass PostEditChangeProperty: apply its encoding reset when the channel type is overridden, unless the encoding is overridden too.
	FPCGTexturePatchChannelParams Params = Settings->Params;
	const UPCGMakeTexturePatchChannelSettings* OriginalSettings = InContext->GetOriginalSettings<UPCGMakeTexturePatchChannelSettings>();
	if (OriginalSettings && OriginalSettings->ChannelType != Settings->ChannelType)
	{
		const FName ParamsName = GET_MEMBER_NAME_CHECKED(UPCGMakeTexturePatchChannelSettings, Params);
		const FName EncodingScaleChain[] = { ParamsName, GET_MEMBER_NAME_CHECKED(FPCGTexturePatchChannelParams, EncodingScale) };
		const FName ZeroInEncodingChain[] = { ParamsName, GET_MEMBER_NAME_CHECKED(FPCGTexturePatchChannelParams, ZeroInEncoding) };

		const bool bEncodingOverridden = InContext->IsValueOverriden(TArrayView<const FName>(&ParamsName, 1))
			|| InContext->IsValueOverriden(EncodingScaleChain)
			|| InContext->IsValueOverriden(ZeroInEncodingChain);

		if (!bEncodingOverridden)
		{
			PCGTexturePatchChannel::ApplyChannelTypeChangeToEncoding(Settings->ChannelType, Params);
		}
	}

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		const UPCGTexture2DSingleBaseData* TextureData = Cast<const UPCGTexture2DSingleBaseData>(Input.Data);
		if (!TextureData)
		{
			PCGLog::InputOutput::LogTypedDataNotFoundWarning(EPCGDataType::BaseTexture, PCGPinConstants::DefaultInputLabel, InContext);
			continue;
		}

		UPCGTexturePatchChannelData* ChannelData = FPCGContext::NewObject_AnyThread<UPCGTexturePatchChannelData>(InContext);
		ChannelData->Initialize(TextureData, Settings->ChannelType, Settings->WeightChannelName, Settings->bApplyHeightMinMaxBlend, Settings->HeightMinMaxBlendDistance, Params);

		// Keep the data attributes of the texture (the channel has no elements).
		PCGMetadataHelpers::FPCGCopyAllAttributesParams CopyParams;
		CopyParams.SourceData = TextureData;
		CopyParams.TargetData = ChannelData;
		CopyParams.DomainMapping = { { PCGMetadataDomainID::Data, PCGMetadataDomainID::Data } };
		CopyParams.OptionalContext = InContext;
		PCGMetadataHelpers::CopyAllAttributes(CopyParams);

		// Copying attributes doesn't carry the cached @Last selector, keep resolving @Last to the same attribute as the texture.
		if (TextureData->HasCachedLastSelector())
		{
			ChannelData->SetLastSelector(TextureData->GetCachedLastSelector());
		}

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Add_GetRef(Input);
		Output.Data = ChannelData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
