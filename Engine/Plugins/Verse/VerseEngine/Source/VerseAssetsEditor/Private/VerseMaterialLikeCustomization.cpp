// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseMaterialLikeCustomization.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Assets/ManifestGenerationUtils.h"
#include "Containers/UnrealString.h"
#include "VerseLogging.h"
#include "Math/Vector2D.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/VerseScreenCoords.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "VerseAssetEditorUtils.h"
#include "VerseLogging.h"

namespace VerseMaterialLikeCustomizationsPrivate
{
	/**
	* Collects the verse::asset classes that satisfy RequiredInterface.
	*/
	static void GetImplementedVerseAssetClasses(
		const UClass* RequiredInterface,
		const UClass* VerseAssetUClass,
		TArray<TObjectKey<UClass>>& OutBaseClasses,
		TArray<UClass*>& OutAllClasses)
	{
		TArray<UClass*> CandidateClasses;
		GetDerivedClasses(VerseAssetUClass, CandidateClasses);

		for (UClass* CandidateClass : CandidateClasses)
		{
			if (!CandidateClass->ImplementsInterface(RequiredInterface))
			{
				continue;
			}

			OutAllClasses.Add(CandidateClass);

			const UClass* SuperClass = CandidateClass->GetSuperClass();
			if (!SuperClass || !SuperClass->ImplementsInterface(RequiredInterface))
			{
				OutBaseClasses.Add(CandidateClass);
			}
		}
	}
} // namespace VerseMaterialLikeCustomizationsPrivate

TSharedRef<IPropertyTypeCustomization> FVerseMaterialLikeCustomization::MakeInstance()
{
	return MakeShared<FVerseMaterialLikeCustomization>();
}

/**
* Prefers the property's declared type; only falls back to inspecting the current value, so a property whose
* declared type is unavailable and whose value is unset may fall back to accepting all verse::asset types.
*/
void FVerseMaterialLikeCustomization::GetSupportedVerseAssetClasses(
	const FObjectProperty* ObjectProperty,
	const TArray<void*>& RawData,
	TArray<TObjectKey<UClass>>& OutBaseClasses,
	TArray<UClass*>& OutAllClasses) const
{
	OutBaseClasses.Reset();
	OutAllClasses.Reset();

	const UClass* const VerseAssetUClass = verse::asset::StaticClass();
	const bool bIsVerseAsset = ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(VerseAssetUClass);
	if (bIsVerseAsset)
	{
		OutBaseClasses.Add(ObjectProperty->PropertyClass);
		UE::VerseAssetsEditor::ExpandVerseAssetBaseClasses(OutBaseClasses, OutAllClasses);
		return;
	}

	// An interface-typed verse var cannot express its type through PropertyClass, so both generators store
	// UObject there and record the interface as metadata instead - UHT for TInterfaceInstance members, and
	// the verse property generator for compiled verse classes. Reading it back recovers the declared type
	// without depending on the property holding a value, and needs no knowledge of specific interfaces.
	static const FName NAME_ObjectMustImplement("ObjectMustImplement");
	if (const FProperty* OwnerProperty = ObjectProperty->GetOwnerProperty())
	{
		if (const UClass* RequiredInterface = OwnerProperty->GetClassMetaData(NAME_ObjectMustImplement))
		{
			VerseMaterialLikeCustomizationsPrivate::GetImplementedVerseAssetClasses(RequiredInterface, VerseAssetUClass, OutBaseClasses, OutAllClasses);
			if (!OutBaseClasses.IsEmpty())
			{
				return;
			}

			OutAllClasses.Reset();
		}
	}

	// No declared type to work from, so derive one from the value. Only material_like is handled here;
	// this is a safety net for properties the metadata above does not describe, and can go once every
	// interface-typed property is confirmed to carry it.
	UClass* CommonBaseClass = nullptr;
	bool bAllImplementMaterialLike = true;
	for (const void* ValueAddress : RawData)
	{
		if (const UObject* Object = ObjectProperty->GetObjectPropertyValue(ValueAddress))
		{
			UClass* Class = Object->GetClass();
			if (!Class || !Class->IsChildOf(VerseAssetUClass))
			{
				continue;
			}

			CommonBaseClass = CommonBaseClass ? UClass::FindCommonBase(CommonBaseClass, Class) : Class;
			bAllImplementMaterialLike &= Class->ImplementsInterface(verse::material_like::StaticClass());
		}
	}

	if (CommonBaseClass && bAllImplementMaterialLike)
	{
		OutBaseClasses.Add(verse::material::StaticClass());
		OutBaseClasses.Add(verse::texture::StaticClass());
	}
	else if (CommonBaseClass)
	{
		OutBaseClasses.Add(CommonBaseClass);
	}
	else
	{
		OutBaseClasses.Add(VerseAssetUClass);
	}

	UE::VerseAssetsEditor::ExpandVerseAssetBaseClasses(OutBaseClasses, OutAllClasses);
}

void FVerseMaterialLikeCustomization::InitializeNewVerseAsset(const FAssetData& AssetData, verse::asset* NewVerseAsset) const
{
#if WITH_VERSE_COMPILER
	verse::texture* TextureAsset = Cast<verse::texture>(NewVerseAsset);
	if (!TextureAsset)
	{
		return;
	}

	int32 PixelWidth = 0;
	int32 PixelHeight = 0;
	if (!verse::VerseAssetsReflection::TryParseTextureDimensions(AssetData, PixelWidth, PixelHeight))
	{
		UE_LOGF(LogVerseFramework, Warning, "Unable to extract texture dimensions for %ls", *AssetData.GetObjectPathString());
		return;
	}

	const FVVector3 SizeInCentimetres = VerseScreenCoords::SizePixelsToCm(FVector2D(PixelWidth, PixelHeight), 1.0f);
	TextureAsset->Width.Init(SizeInCentimetres.Left, TextureAsset);
	TextureAsset->Height.Init(SizeInCentimetres.Up, TextureAsset);
#endif
}
