// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/PCGTexturePatchChannelData.h"

#include "PCGContext.h"
#include "Data/PCGTextureData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"

#include "Engine/Texture.h"
#include "Misc/StringBuilder.h"
#include "Serialization/ArchiveCrc32.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTexturePatchChannelData)

namespace UE::MeshPartition
{

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfoTexturePatchChannel, UPCGTexturePatchChannelData)

UPCGTexturePatchChannelData::UPCGTexturePatchChannelData(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Generic nodes (e.g. Write Data Index, Tags To Data Attributes) expect any data they duplicate to have metadata.
	Metadata = ObjectInitializer.CreateDefaultSubobject<UPCGMetadata>(this, TEXT("Metadata"));
	Metadata->SetupDomain(PCGMetadataDomainID::Data, /*bIsDefault=*/true);
}

void UPCGTexturePatchChannelData::Initialize(const UPCGTexture2DSingleBaseData* InTextureData, EPCGTexturePatchChannelType InChannelType, FName InWeightChannelName,
	bool bInApplyHeightMinMaxBlend, double InHeightMinMaxBlendDistance, const FPCGTexturePatchChannelParams& InParams)
{
	TextureData = InTextureData;
	ChannelType = InChannelType;

	const bool bIsWeight = (InChannelType == EPCGTexturePatchChannelType::Weight);
	WeightChannelName = bIsWeight ? InWeightChannelName : NAME_None;
	bApplyHeightMinMaxBlend = bIsWeight && bInApplyHeightMinMaxBlend;
	// Overrides bypass the property clamp, and the blend divides by the distance.
	HeightMinMaxBlendDistance = bApplyHeightMinMaxBlend ? FMath::Max(InHeightMinMaxBlendDistance, 0.0) : 0.0;
	Params = InParams;
}

const UPCGTexture2DSingleBaseData* UPCGTexturePatchChannelData::GetTextureData() const
{
	return Cast<const UPCGTexture2DSingleBaseData>(TextureData.Get());
}

bool UPCGTexturePatchChannelData::IsCacheable() const
{
	// Caching this data would retain the wrapped texture, so forward its cacheability (exported GPU textures are not cacheable).
	const UPCGData* Texture = TextureData.Get();
	return Super::IsCacheable() && (!Texture || Texture->IsCacheable());
}

void UPCGTexturePatchChannelData::ReleaseTransientResources(const TCHAR* InReason)
{
	// Drop the texture reference, the texture releases its transient resources once nothing references it.
	TextureData = nullptr;
}

FPCGCrc UPCGTexturePatchChannelData::ComputeCrc(bool bFullDataCrc) const
{
	FArchiveCrc32 Ar;
	AddToCrc(Ar, bFullDataCrc);

	// Chain the CRC of the wrapped texture.
	if (const UPCGData* Texture = TextureData.Get())
	{
		uint32 TextureCrc = Texture->GetOrComputeCrc(bFullDataCrc).GetValue();
		Ar << TextureCrc;
	}

	return FPCGCrc(Ar.GetCrc());
}

void UPCGTexturePatchChannelData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	FString ClassName = StaticClass()->GetPathName();
	Ar << ClassName;

	uint8 ChannelTypeValue = static_cast<uint8>(ChannelType);
	Ar << ChannelTypeValue;

	FName WeightChannelNameCopy = WeightChannelName;
	Ar << WeightChannelNameCopy;

	bool bApplyHeightMinMaxBlendCopy = bApplyHeightMinMaxBlend;
	Ar << bApplyHeightMinMaxBlendCopy;

	double HeightMinMaxBlendDistanceCopy = HeightMinMaxBlendDistance;
	Ar << HeightMinMaxBlendDistanceCopy;

	FPCGTexturePatchChannelParams ParamsCopy = Params;
	FPCGTexturePatchChannelParams::StaticStruct()->SerializeBin(Ar, &ParamsCopy);

	if (Metadata)
	{
		Metadata->AddToCrc(Ar, bFullDataCrc);
	}
}

UPCGData* UPCGTexturePatchChannelData::DuplicateData(FPCGContext* Context, bool bInitializeMetadata) const
{
	UPCGTexturePatchChannelData* NewData = FPCGContext::NewObject_AnyThread<UPCGTexturePatchChannelData>(Context);
	NewData->Initialize(GetTextureData(), ChannelType, WeightChannelName, bApplyHeightMinMaxBlend, HeightMinMaxBlendDistance, Params);

	if (bInitializeMetadata && Metadata)
	{
		check(NewData->Metadata);
		NewData->Metadata->InitializeAsCopy(FPCGMetadataInitializeParams(Metadata));
	}

	if (bHasCachedLastSelector)
	{
		NewData->SetLastSelector(CachedLastSelector);
	}

	return NewData;
}

bool UPCGTexturePatchChannelData::HasCachedLastSelector() const
{
	return bHasCachedLastSelector || (Metadata && Metadata->GetAttributeCount() > 0);
}

FPCGAttributePropertyInputSelector UPCGTexturePatchChannelData::GetCachedLastSelector() const
{
	if (bHasCachedLastSelector)
	{
		return CachedLastSelector;
	}

	// Same as UPCGParamData: fall back to the latest attribute, to catch attributes created without accessors.
	FPCGAttributePropertyInputSelector Selector;
	if (Metadata && Metadata->GetAttributeCount() > 0)
	{
		Selector.SetAttributeName(Metadata->GetLatestAttributeNameOrNone());
	}

	return Selector;
}

void UPCGTexturePatchChannelData::SetLastSelector(const FPCGAttributePropertySelector& InSelector)
{
	// Only attributes are meaningful on this data, and @Last/@Source can't refer to themselves.
	if (InSelector.GetSelection() != EPCGAttributePropertySelection::Attribute
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::LastAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::LastCreatedAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::SourceAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::SourceNameAttributeName)
	{
		return;
	}

	bHasCachedLastSelector = true;
	CachedLastSelector.ImportFromOtherSelector(InSelector);
}

void UPCGTexturePatchChannelData::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	// The texture isn't part of this data's network (see TextureData), so count it here. A texture also cached on its own is counted twice,
	// which overestimates rather than exceeds the cache budget.
	if (const UPCGData* Texture = TextureData.Get())
	{
		// Doesn't modify the texture in the mode used by the graph cache, same cast as FPCGDataCollection::GetResourceSizeEx.
		const_cast<UPCGData*>(Texture)->GetResourceSizeEx(CumulativeResourceSize);
	}
}

#if !NO_LOGGING
bool UPCGTexturePatchChannelData::GetDescriptionString(const FPCGDescriptionParams& InParams, FString* OutDescription) const
{
	if (!OutDescription)
	{
		return true;
	}

	TStringBuilder<512> Description;
	Description.Appendf(TEXT("%s (Type: %s)"), *GetName(), *GetClass()->GetName());

	if (ChannelType == EPCGTexturePatchChannelType::Height)
	{
		Description.Append(TEXT("\n  Channel: Height"));
	}
	else
	{
		Description.Appendf(TEXT("\n  Channel: Weight '%s'"), *WeightChannelName.ToString());

		if (bApplyHeightMinMaxBlend)
		{
			Description.Appendf(TEXT("\n  Apply Height Min Max Blend, Blend Distance: %g"), HeightMinMaxBlendDistance);
		}
	}

	const UPCGTexture2DSingleBaseData* Texture = GetTextureData();
	if (!Texture)
	{
		Description.Append(TEXT("\n  Texture: None"));
	}
	else if (const UTexture* TextureObject = Texture->GetTexture())
	{
		Description.Appendf(TEXT("\n  Texture: %s"), *TextureObject->GetPathName());
	}
	else
	{
		Description.Appendf(TEXT("\n  Texture: %s (GPU)"), *Texture->GetName());
	}

	Description.Appendf(TEXT("\n  Texture Channel: %d, Encoding Scale: %g, Zero In Encoding: %g"), Params.TextureChannelIndex, Params.EncodingScale, Params.ZeroInEncoding);

	*OutDescription = Description.ToString();
	return true;
}
#endif // !NO_LOGGING

} // namespace UE::MeshPartition
