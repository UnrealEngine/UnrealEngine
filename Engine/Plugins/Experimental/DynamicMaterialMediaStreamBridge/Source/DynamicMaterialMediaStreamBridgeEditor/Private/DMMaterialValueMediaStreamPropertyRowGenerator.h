// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UI/PropertyGenerators/DMComponentPropertyRowGenerator.h"

class UMediaStream;

class FDMMaterialValueMediaStreamPropertyRowGenerator : public FDMComponentPropertyRowGenerator
{
public:
	static const TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator>& Get();

	virtual ~FDMMaterialValueMediaStreamPropertyRowGenerator() override = default;

	//~ Begin FDMComponentPropertyRowGenerator
	virtual void AddComponentProperties(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget, UDMMaterialComponent* InComponent,
		TArray<FDMPropertyHandle>& InOutPropertyRows, TSet<UDMMaterialComponent*>& InOutProcessedObjects) override;
	//~ End FDMComponentPropertyRowGenerator

	void AddSourceProperty(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget, TArray<FDMPropertyHandle>& InOutPropertyRows, 
		UMediaStream* InMediaStream);

	void AddPlayerProperty(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget, TArray<FDMPropertyHandle>& InOutPropertyRows,
		UMediaStream* InMediaStream);
};
