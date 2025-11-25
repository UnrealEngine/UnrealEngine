// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

#include "JsonSchema/JsonSchemaPropertyFilter.h"
#include "JsonSchema/JsonSchemaEditorMetadata.h"

/**
 * Base class for Modular Feature - Editor functionality that the Runtime module will call when in Editor, to collect metadata.
 * See Editor module for derivation and registration.
 */
class IJsonUtilitiesModularFeature : public IModularFeature
{
public:
	
	JSONUTILITIES_API static const FName Name;

	JSONUTILITIES_API IJsonUtilitiesModularFeature();
	virtual ~IJsonUtilitiesModularFeature() = default;
	
	JSONUTILITIES_API static IJsonUtilitiesModularFeature* Get();

	
	virtual void FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter()) const = 0;

	virtual void UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter()) const = 0;
};
