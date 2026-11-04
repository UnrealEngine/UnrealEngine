// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineEditorOnlyDataAsset.h"

#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

void UAnimGenOfflineEditorOnlyDataAsset::PostLoad()
{
	GetPackage()->SetPackageFlags(PKG_EditorOnly);
	Super::PostLoad();
}

void UAnimGenOfflineEditorOnlyDataAsset::PreSave(FObjectPreSaveContext SaveContext)
{
	GetPackage()->SetPackageFlags(PKG_EditorOnly);
	Super::PreSave(SaveContext);
}
