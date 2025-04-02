// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblySchema.h"

#include "AssetToolsModule.h"
#include "Modules/ModuleManager.h"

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
		// We mark the new thumbnail as pending until the next time that the brush is requested from an external caller.
		// This is because Slate holds on to the brush pointer, and assumes (in many places) that it will remain valid.
		// So if we reset the brush pointer or reset its resource object now, we run the risk of crashing within Slate
		// somewhere when it tries to access the stale brush.
		bThumbnailPendingReset = true;
	}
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

bool UCineAssemblySchema::SupportsRename()
{
	return bSupportsRename;
}

void UCineAssemblySchema::UpdateThumbnailBrush()
{
	if (ThumbnailImage)
	{
		if (!ThumbnailBrush.IsValid())
		{
			ThumbnailBrush = MakeShareable(new FSlateBrush());
		}

		ThumbnailBrush->SetResourceObject(ThumbnailImage);
		ThumbnailBrush->ImageSize = FVector2D(64.0f, 64.0f);
	}
	else
	{
		ThumbnailBrush.Reset();
	}
}

FSlateBrush* UCineAssemblySchema::GetThumbnailBrush()
{
	if (bThumbnailPendingReset)
	{
		UpdateThumbnailBrush();
	}

	return ThumbnailBrush.Get();
}
