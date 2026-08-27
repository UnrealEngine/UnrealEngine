// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetCustomization.h"

#include "Assets/AssetTypes.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

TSharedRef<IPropertyTypeCustomization> FVerseAssetCustomization::MakeInstance()
{
	return MakeShared<FVerseAssetCustomization>();
}

void FVerseAssetCustomization::GetSupportedVerseAssetClasses(
	const FObjectProperty* ObjectProperty,
	const TArray<void*>& RawData,
	TArray<TObjectKey<UClass>>& OutBaseClasses,
	TArray<UClass*>& OutAllClasses) const
{
	OutBaseClasses.Reset();
	OutAllClasses.Reset();

	UClass* VerseAssetBaseClass = ObjectProperty->PropertyClass;
	if (verse::asset::StaticClass()->IsChildOf(VerseAssetBaseClass))
	{
		VerseAssetBaseClass = verse::asset::StaticClass();
	}

	OutBaseClasses.Add(VerseAssetBaseClass);
	VerseAssetCustomizationUtils::ExpandVerseAssetBaseClasses(OutBaseClasses, OutAllClasses);
}
