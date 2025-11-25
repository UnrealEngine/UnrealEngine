// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonUtilitiesEditorModularFeature.h"

#include "JsonSchema/JsonSchemaGeneratorEditor.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

/*virtual*/ void FJsonUtilitiesEditorModularFeature::FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
	FJsonSchemaEditorMetadata& OutEditorMetadata,
	const FJsonSchemaPropertyFilter& PropertyFilter) const
{
	FJsonSchemaGeneratorEditor::FPropertyToJsonSchemaMetadata(Property,
		OutEditorMetadata,
		PropertyFilter);
}

/*virtual*/ void FJsonUtilitiesEditorModularFeature::UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
	FJsonSchemaEditorMetadata& OutEditorMetadata,
	const FJsonSchemaPropertyFilter& PropertyFilter) const
{
	return FJsonSchemaGeneratorEditor::UStructToJsonSchemaMetadata(Struct,
		OutEditorMetadata,
		PropertyFilter);
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS
