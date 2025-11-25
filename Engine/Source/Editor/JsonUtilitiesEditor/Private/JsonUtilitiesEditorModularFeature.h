// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JsonUtilitiesModularFeature.h"

/**
 * Derived class for Modular Feature - Editor functionality that the Runtime module will call when in Editor, to collect metadata.
 * Registered in Editor module.
 */
class FJsonUtilitiesEditorModularFeature : public IJsonUtilitiesModularFeature
{
public:

	JSONUTILITIESEDITOR_API virtual void FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter()) const override;

	JSONUTILITIESEDITOR_API virtual void UStructToJsonSchemaMetadata(TNotNull<const UStruct*>,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter()) const override;
};
