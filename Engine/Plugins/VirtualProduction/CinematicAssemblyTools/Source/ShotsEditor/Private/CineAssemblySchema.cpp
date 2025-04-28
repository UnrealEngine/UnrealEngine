// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblySchema.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Modules/ModuleManager.h"

const FSoftObjectPath UCineAssemblySchema::DefaultThumbnailPath = FSoftObjectPath(TEXT("/CinematicAssemblyTools/DefaultSchemaThumbnail.DefaultSchemaThumbnail"));

UCineAssemblySchema::UCineAssemblySchema()
{
	if (!HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		ThumbnailBrush = MakeShared<FSlateBrush>();
		ThumbnailBrush->ImageSize = FVector2D(64.0f, 64.0f);
		UpdateThumbnailBrush();
	}
}

void UCineAssemblySchema::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	for (FAssemblyMetadataDesc& Desc : AssemblyMetadata)
	{
		Ar << Desc.DefaultValue;
	}
}

void UCineAssemblySchema::PostLoad()
{
	Super::PostLoad();

	UpdateThumbnailBrush();
}

void UCineAssemblySchema::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UCineAssemblySchema, ThumbnailImage))
	{
		UpdateThumbnailBrush();
	}
}

const FSlateBrush* UCineAssemblySchema::GetThumbnailBrush() const
{
	return ThumbnailBrush.Get();
}

bool UCineAssemblySchema::SupportsRename() const
{
	return bSupportsRename;
}

void UCineAssemblySchema::RenameAsset()
{
	// The default behavior for schema assets is to not allow renaming from Content Browser.
	// However, this function relies on renaming being supported, so we temporarily enable to do the programmatic rename.
	bSupportsRename = true;

	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

	const FSoftObjectPath OldObjectPath = FSoftObjectPath(this);

	const FTopLevelAssetPath NewAssetPath(*GetPathName(), *SchemaName);
	const FSoftObjectPath NewObjectPath(NewAssetPath);

	FAssetRenameData RenameData = FAssetRenameData(OldObjectPath, NewObjectPath);
	AssetTools.RenameAssets({ RenameData });

	bSupportsRename = false;
}

void UCineAssemblySchema::UpdateThumbnailBrush()
{
	if (ThumbnailImage)
	{
		ThumbnailBrush->SetResourceObject(ThumbnailImage);
	}
	else
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
		const FAssetData ThumbnailAssetData = AssetRegistryModule.Get().GetAssetByObjectPath(DefaultThumbnailPath);

		ThumbnailBrush->SetResourceObject(ThumbnailAssetData.GetAsset());
	}
}
