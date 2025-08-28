// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "UserAssetTagEditorMenuContexts.generated.h"

UCLASS()
class USERASSETTAGSEDITOR_API UUserAssetTagEditorContext : public UObject
{
	GENERATED_BODY()

public:
	TWeakPtr<class SUserAssetTagsEditor> UserAssetTagsEditor;
};