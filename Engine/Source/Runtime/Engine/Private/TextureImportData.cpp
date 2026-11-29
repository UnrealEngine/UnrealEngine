// Copyright Epic Games, Inc. All Rights Reserved.

#include "TextureImportData.h"
#include "EditorFramework/AssetImportData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextureImportData)

#if WITH_EDITORONLY_DATA

void FTextureImportData::PostInitProperties()
{
	if (!GetOwner().HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		AssetImportData = NewObject<UAssetImportData>(&GetOwner(), TEXT("AssetImportData"));
	}
}

void FTextureImportData::PostLoad()
{
	if (AssetImportData == nullptr)
	{
		AssetImportData = NewObject<UAssetImportData>(&GetOwner(), TEXT("AssetImportData"));
	}

	if (!SourceFilePath_DEPRECATED.IsEmpty())
	{
		FAssetImportInfo Info;
		Info.Insert(FAssetImportInfo::FSourceFile(SourceFilePath_DEPRECATED));
		AssetImportData->SourceData = MoveTemp(Info);
	}
}

#endif // WITH_EDITORONLY_DATA
