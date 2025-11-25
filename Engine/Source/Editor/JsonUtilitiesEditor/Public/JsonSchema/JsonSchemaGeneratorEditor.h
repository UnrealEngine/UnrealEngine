// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"

#include "JsonSchema/JsonSchemaPropertyFilter.h"
#include "JsonSchema/JsonSchemaEditorMetadata.h"

class [[deprecated("Experimental class - Subject to change")]] FJsonSchemaGeneratorEditor
{
public:
	
	/**
	 * Usually not called by a developer directly. Used by the Runtime module via the Module Feature.
	 * 
	 * @param Property The property to collect metadata for.
	 * @param OutEditorMetadata The collected property metadata.
	 * @param PropertyFilter Determines how to filter collected struct and property data.
	 */
	JSONUTILITIESEDITOR_API static void FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter());

	/**
	 * Usually not called by a developer directly. Used by the Runtime module via the Module Feature.
	 * 
	 * Recursively walks Struct's property hierarchy, collecting editor-only meta-data like
	 * tooltips and other Meta values, caching them in the cookable OutEditorMetadata.
	 *
	 * e.g:
	 *
	 *		// Details for a person
	 *		USTRUCT()
	 *		struct FPerson
	 *		{
	 *			GENERATED_BODY()
	 *	
	 *			// Full name
	 *			UPROPERTY()
	 *			FString Name;
	 *
	 *			// How old they are
	 *			UPROPERTY(meta = (ClampMin = "1"))
	 *			int32 Age;
	 *		}
	 *
	 *		// A family of people
	 *		USTRUCT()
	 *		struct FFamily
	 *		{
	 *			// Members of this family
	 *			UPROPERTY()
	 *			TArray<FPerson> Members; 
	 *		}
	 *
	 *		-> metadata:
	 *			description -> "A family of people"
	 *			PropertyMetadata ->
	 *				Members = "Members of this family"
	 *				Members.Name = "Full name"
	 *				Members.Age = "How old they are" (ClampMin = 1)
	 *
	 * Note: When Struct is a UFunction, function parameter descriptions will be harvested from doxygen markup in the function comment e.g:
	 *
	 *		// Returns the best friend of the given person
	 *		// Person: The person to find the best friend of
	 * 		UFUNCTION()
	 * 		FPerson GetBestFriend(const FPerson& Person)
	 *
	 * 		-> metadata:
	 *			description -> "Returns the best friend of the given person"
	 *			PropertyMetadata -> Person -> "The person to find the best friend of"
	 *
	 * @param Struct The type to collect property data for. Can be either UScriptStruct, UClass or UFunction.
	 * @param OutEditorMetadata The collected property metadata.
	 * @param PropertyFilter Determines how to filter collected struct and property data.
	 */
	JSONUTILITIESEDITOR_API static void UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
		FJsonSchemaEditorMetadata& OutEditorMetadata,
		const FJsonSchemaPropertyFilter& PropertyFilter = FJsonSchemaPropertyFilter());
};
