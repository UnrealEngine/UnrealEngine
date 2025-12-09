// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonUtilitiesEditorModularFeature.h"

#include "JsonSchema/JsonSchemaGeneratorEditor.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

/*virtual*/ FJsonSchemaEditorMetadata FJsonUtilitiesEditorModularFeature::FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
	const FJsonSchemaPropertyFilter& PropertyFilter) const
{
	return FJsonSchemaGeneratorEditor::FPropertyToJsonSchemaMetadata(Property, PropertyFilter);
}

/*virtual*/ FJsonSchemaEditorMetadata FJsonUtilitiesEditorModularFeature::UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter) const
{
	return FJsonSchemaGeneratorEditor::UStructToJsonSchemaMetadata(Struct, PropertyFilter);
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS
