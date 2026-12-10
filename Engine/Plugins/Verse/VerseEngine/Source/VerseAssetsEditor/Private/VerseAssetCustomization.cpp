// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetCustomization.h"

#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "VerseAssetEditorUtils.h"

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

	OutBaseClasses.Add(UE::VerseAssetsEditor::GetVerseAssetBaseClass(ObjectProperty->PropertyClass));
	UE::VerseAssetsEditor::ExpandVerseAssetBaseClasses(OutBaseClasses, OutAllClasses);
}
