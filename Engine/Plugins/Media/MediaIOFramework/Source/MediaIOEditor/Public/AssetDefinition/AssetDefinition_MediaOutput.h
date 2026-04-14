// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "AssetDefinitionDefault.h"
#include "MediaOutput.h"
#include "AssetDefinition_MediaOutput.generated.h"

UCLASS(Abstract)
class UAssetDefinition_MediaOutput : public UAssetDefinitionDefault
{
	GENERATED_BODY()
public:
	// UAssetDefinition Begin
	virtual FLinearColor GetAssetColor() const override { return FColor::White; }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return UMediaOutput::StaticClass(); }
	virtual bool CanImport() const override { return false; }
	// UAssetDefinition End
};
