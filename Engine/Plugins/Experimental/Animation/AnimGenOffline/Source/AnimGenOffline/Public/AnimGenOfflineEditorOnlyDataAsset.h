// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "AnimGenOfflineEditorOnlyDataAsset.generated.h"

// Base for AnimGenOffline data assets that must never reach a cooked build.
// The editor only package flag is forced on both load and save so it survives packages written before it existed.
UCLASS(Abstract)
class ANIMGENOFFLINE_API UAnimGenOfflineEditorOnlyDataAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	virtual void PostLoad() override;
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
};
