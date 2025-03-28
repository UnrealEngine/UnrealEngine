// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacter.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterLog.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterPipelineSpecification.h"

#include "AssetRegistry/AssetData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/TransactionObjectEvent.h"
#include "Logging/StructuredLog.h"
#include "Engine/Texture2D.h"

namespace UE::MetaHuman
{
	/**
	* Utility function to read and write compressed editor bulk data
	*/
	static void CompressAndUpdateBulkData(UE::Serialization::FEditorBulkData& InBulkData, const FSharedBuffer& InBuffer, UObject* InOwner)
	{
		FCompressedBuffer CompressedPayLoad = FCompressedBuffer::Compress(InBuffer);
		InBulkData.UpdatePayload(CompressedPayLoad, InOwner);
	}

	static void CompressAndUpdateBulkData(UE::Serialization::FEditorBulkData& InBulkData, FMemoryView InData, UObject* InOwner)
	{
		FSharedBuffer Payload = FSharedBuffer::Clone(InData);
		CompressAndUpdateBulkData(InBulkData, Payload, InOwner);
	}

	[[nodiscard]] static FSharedBuffer GetBufferBulkData(const UE::Serialization::FEditorBulkData& InBulkData)
	{
		FSharedBuffer PayloadData;

		if (InBulkData.HasPayloadData())
		{
			TSharedFuture<FSharedBuffer> PayloadFuture = InBulkData.GetPayload();
			PayloadData = PayloadFuture.Get();
		}

		return PayloadData;
	}

	template<typename TEnum>
	static TMap<TEnum, TObjectPtr<UTexture2D>> LoadTextures(const TMap<TEnum, TSoftObjectPtr<UTexture2D>>& InSoftTextures)
	{
		TMap<TEnum, TObjectPtr<UTexture2D>> LoadedTextures;
		for (const TPair<TEnum, TSoftObjectPtr<UTexture2D>>& SoftTexturePair : InSoftTextures)
		{
			const TEnum TextureType = SoftTexturePair.Key;
			const TSoftObjectPtr<UTexture2D> Texture = SoftTexturePair.Value;

			if (!Texture.IsNull())
			{
				LoadedTextures.Add(TextureType, Texture.LoadSynchronous());
			}
		}
		return LoadedTextures;
	}
}

void FMetaHumanCharacterGeneratedAssets::RemoveAssetMetadata(TNotNull<const UObject*> InAsset)
{
	Metadata.RemoveAll(
		[InAsset](const FMetaHumanGeneratedAssetMetadata& Candidate)
		{
			return Candidate.Object == InAsset;
		}
	);
}

void FMetaHumanCharacterSkinTextureSet::Append(const FMetaHumanCharacterSkinTextureSet& InOther)
{
	Face.Append(InOther.Face);
	Chest.Append(InOther.Chest);
	Body.Append(InOther.Body);
}

FMetaHumanCharacterSkinTextureSet FMetaHumanCharacterSkinTextureSoftSet::LoadTextureSet() const
{
	return FMetaHumanCharacterSkinTextureSet
	{
		.Face = UE::MetaHuman::LoadTextures(Face),
		.Chest = UE::MetaHuman::LoadTextures(Chest),
		.Body = UE::MetaHuman::LoadTextures(Body)
	};
}

FMetaHumanCharacterSkinTextureSet FMetaHumanCharacterSkinSettings::GetFinalSkinTextureSet(const FMetaHumanCharacterSkinTextureSet& InSkinTextureSet) const
{
	FMetaHumanCharacterSkinTextureSet FinalSkinTextureSet = InSkinTextureSet;

	if (bEnableTextureOverrides)
	{
		FMetaHumanCharacterSkinTextureSet LoadedOverrides = TextureOverrides.LoadTextureSet();

		FinalSkinTextureSet.Append(LoadedOverrides);
	}

	return FinalSkinTextureSet;
}

UMetaHumanCharacter::UMetaHumanCharacter()
{
	for (EFaceTextureType TextureType : TEnumRange<EFaceTextureType>())
	{
		// Need to make sure the map with bulk data doesn't change in order to avoid data from being moved
		// when adding new entries to it, so allocate all entries here
		SynthesizedFaceTexturesData.Add(TextureType);
	}

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
#if WITH_EDITORONLY_DATA
		InternalPalette = CreateDefaultSubobject<UMetaHumanCharacterPalette>(TEXT("InternalPreviewPalette"));
		// Allow the internal palette to be referenced from other packages, such as Character Instance assets
		InternalPalette->SetFlags(RF_Public);

#endif
		InternalBuildPalette = CreateDefaultSubobject<UMetaHumanCharacterPalette>(TEXT("InternalBuildPalette"));
		InternalBuildPalette->SetFlags(RF_Public);

#if WITH_EDITOR
		// If the palette's pipeline changes, that could cause this Character to be removed from its slot, so
		// make sure it's still set up correctly.
		InternalPalette->OnPipelineChanged.AddUObject(this, &UMetaHumanCharacter::ConfigurePalette, InternalPalette);
		InternalBuildPalette->OnPipelineChanged.AddUObject(this, &UMetaHumanCharacter::ConfigurePalette, InternalBuildPalette);
#endif
	}
}

#if WITH_EDITOR
void UMetaHumanCharacter::PostInitProperties()
{
	Super::PostInitProperties();

	ConfigurePalettes();
}

void UMetaHumanCharacter::PostLoad()
{
	Super::PostLoad();

	ConfigurePalettes();
}

void UMetaHumanCharacter::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacter, WardrobePaths)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacter, WardrobePaths))
	{
		OnWardrobePathsChanged.Broadcast();
	}
}

void UMetaHumanCharacter::PostTransacted(const FTransactionObjectEvent& InTransactionEvent)
{
	Super::PostTransacted(InTransactionEvent);

	if (InTransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo)
	{
		TArray<FName> PropertiesChanged = InTransactionEvent.GetChangedProperties();

		if (PropertiesChanged.Contains(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacter, WardrobePaths)))
		{
			OnWardrobePathsChanged.Broadcast();
		}
	}
}
#endif // WITH_EDITOR

void UMetaHumanCharacter::Serialize(FArchive& InAr)
{
	Super::Serialize(InAr);

	FaceStateBulkData.Serialize(InAr, this);
	FaceDNABulkData.Serialize(InAr, this);
	BodyStateBulkData.Serialize(InAr, this);

	for (TPair<EFaceTextureType, UE::Serialization::FEditorBulkData>& TextureBulkDataPair : SynthesizedFaceTexturesData)
	{
		TextureBulkDataPair.Value.Serialize(InAr, this);
	}

#if WITH_EDITOR
	for (FObjectThumbnail* Thumbnail : { &FaceThumbnail, &BodyThumbnail })
	{
		if (Thumbnail->GetImageWidth() > 0 && Thumbnail->GetImageHeight() > 0 && Thumbnail->GetCompressedDataSize() > 0)
		{
			Thumbnail->Serialize(InAr);
		}
	}
#endif
}

bool UMetaHumanCharacter::IsCharacterValid() const
{
	// TODO: BodyState won't have valid data at this point
	return FaceStateBulkData.HasPayloadData(); // && BodyStateBulkData.HasPayloadData();
}

void UMetaHumanCharacter::SetFaceStateData(const FSharedBuffer& InFaceStateData)
{
	UE::MetaHuman::CompressAndUpdateBulkData(FaceStateBulkData, InFaceStateData, this);
}

FSharedBuffer UMetaHumanCharacter::GetFaceStateData() const
{
	return UE::MetaHuman::GetBufferBulkData(FaceStateBulkData);
}

void UMetaHumanCharacter::SetFaceDNABuffer(TConstArrayView<uint8> InFaceDNABuffer, bool bInSetCharacterEditable)
{
	FaceDNABulkData.UpdatePayload(FSharedBuffer::MakeView(InFaceDNABuffer.GetData(), InFaceDNABuffer.Num()));
	bIsEditable = bInSetCharacterEditable;
}

bool UMetaHumanCharacter::IsCharacterEditable() const
{
	return bIsEditable;
}


bool UMetaHumanCharacter::HasFaceDNA() const
{
	return FaceDNABulkData.HasPayloadData();
}

TArray<uint8> UMetaHumanCharacter::GetFaceDNABuffer() const
{
	if (FaceDNABulkData.HasPayloadData())
	{
		TArray<uint8> DNABuffer;
		FSharedBuffer Payload = FaceDNABulkData.GetPayload().Get();
		DNABuffer.Append((const uint8*)Payload.GetData(), Payload.GetSize());
	
		return DNABuffer;
	}

	return {};
}

void UMetaHumanCharacter::SetBodyFaceData(const FSharedBuffer& InBodyStateData)
{
	UE::MetaHuman::CompressAndUpdateBulkData(BodyStateBulkData, InBodyStateData, this);
}

FSharedBuffer UMetaHumanCharacter::GetBodyStateData() const
{
	return UE::MetaHuman::GetBufferBulkData(BodyStateBulkData);
}

bool UMetaHumanCharacter::HasSynthesizedTextures() const
{
	return !SynthesizedFaceTexturesInfo.IsEmpty();
}

void UMetaHumanCharacter::SetHasHighResolutionTextures(bool bInHasHighResolutionTextures)
{
	bHasHighResolutionTextures = bInHasHighResolutionTextures;
}

bool UMetaHumanCharacter::HasHighResolutionTextures() const
{
	return bHasHighResolutionTextures;
}

void UMetaHumanCharacter::StoreSynthesizedFaceTexture(EFaceTextureType InTextureType, const FImage& InTextureData)
{
	FMetaHumanCharacterTextureInfo& TextureInfo = SynthesizedFaceTexturesInfo.FindOrAdd(InTextureType);
	TextureInfo.Init(InTextureData);

	UE::Serialization::FEditorBulkData& BulkData = SynthesizedFaceTexturesData[InTextureType];

	FMemoryView Data(InTextureData.RawData.GetData(), InTextureData.GetImageSizeBytes());
	UE::MetaHuman::CompressAndUpdateBulkData(BulkData, Data, this);
}

TFuture<FSharedBuffer> UMetaHumanCharacter::GetSynthesizedFaceTextureDataAsync(EFaceTextureType InTextureType) const
{
	check(SynthesizedFaceTexturesData.Contains(InTextureType));
	return SynthesizedFaceTexturesData[InTextureType].GetPayload();
}

#if WITH_EDITORONLY_DATA
TObjectPtr<UMetaHumanCharacterPalette> UMetaHumanCharacter::GetMutableInternalPreviewPalette()
{
	return InternalPalette;
}

const TObjectPtr<UMetaHumanCharacterPalette> UMetaHumanCharacter::GetInternalPreviewPalette() const
{
	return InternalPalette;
}
#endif

TObjectPtr<UMetaHumanCharacterPalette> UMetaHumanCharacter::GetMutableInternalBuildPalette()
{
	return InternalBuildPalette;
}

const TObjectPtr<UMetaHumanCharacterPalette> UMetaHumanCharacter::GetInternalBuildPalette() const
{
	return InternalBuildPalette;
}

#if WITH_EDITOR
void UMetaHumanCharacter::ConfigurePalettes()
{
	ConfigurePalette(InternalPalette);
	ConfigurePalette(InternalBuildPalette);
}

void UMetaHumanCharacter::ConfigurePalette(TObjectPtr<UMetaHumanCharacterPalette> InPalette) const
{
	// Ensure the Character slot has this Character as the only item in it

	if (HasAnyFlags(RF_ClassDefaultObject | RF_NeedInitialization))
	{
		// No action needed on the CDO or when the object needs initialization.
		// This function will be called again during PostLoad, when palette
		// is properly initialized
		return;
	}

	// All instances apart from the CDO should have a palette
	check(InPalette);

	if (!InPalette->GetPipeline())
	{
		return;
	}

	int32 NumCharacters = 0;
	TOptional<FMetaHumanPaletteItemKey> CharacterItemKey;
	for (const FMetaHumanCharacterPaletteItem& Item : InPalette->GetItems())
	{
		if (Item.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
		{
			NumCharacters++;

			if (NumCharacters == 1
				&& Item.PrincipalAsset == this)
			{
				CharacterItemKey = Item.GetItemKey();
				InPalette->GetDefaultInstance()->SetSingleSlotSelection(UE::MetaHuman::CharacterPipelineSlots::Character, CharacterItemKey.GetValue());
			}
		}
	}

	if (NumCharacters == 1
		&& CharacterItemKey.IsSet())
	{
		// The palette contains just one character and it's the right one
		return;
	}

	// The palette is not set up for this character, so clear any existing characters and set it 
	// up correctly.

	InPalette->RemoveAllItemsForSlot(UE::MetaHuman::CharacterPipelineSlots::Character);

	const FAssetData CharacterAssetData(this);
	if (!InPalette->GetEditorPipeline()->CanMakePartFromAsset(UE::MetaHuman::CharacterPipelineSlots::Character, CharacterAssetData))
	{
		UE_LOGFMT(LogMetaHumanCharacter, Error, "The Character Pipeline assigned to {Character} doesn't have a compatible Character slot", GetPathName());
		return;
	}

	TSharedRef<FMetaHumanCharacterPaletteItem> Part = InPalette->GetEditorPipeline()->MakePartFromAsset(
		UE::MetaHuman::CharacterPipelineSlots::Character,
		CharacterAssetData);

	// Ensure Character item key is unique
	Part->Variation = InPalette->GenerateUniqueVariationName(Part->GetItemKey());
	
	// The add operation should succeed because the key should be unique
	verify(InPalette->TryAddItem(Part.Get()));

	InPalette->GetMutableDefaultInstance()->SetSingleSlotSelection(UE::MetaHuman::CharacterPipelineSlots::Character, Part->GetItemKey());
}

FObjectThumbnail* UMetaHumanCharacter::GetFaceThumbnail()
{
	return &FaceThumbnail;
}

FObjectThumbnail* UMetaHumanCharacter::GetBodyThumbnail()
{
	return &BodyThumbnail;
}


#endif // WITH_EDITOR