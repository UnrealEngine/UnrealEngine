// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Optional.h"

#include "ModelContextProtocolMetaData.generated.h"

struct FJsonSchemaEditorMetadata;
struct FJsonSchemaPropertyFilter;

/** Cached editor-only property meta-data in a cookable form */
USTRUCT()
struct FModelContextProtocolPropertyMetaData
{
	GENERATED_BODY()

	/** Property description derived from its tooltip / native code comment */
	UPROPERTY()
	TOptional<FText> Description;

	/** Property's Meta ClampMin e.g: UPROPERTY(Meta = (ClampMin = "1")) */
	UPROPERTY()
	TOptional<double> ClampMin;

	/** Property's Meta ClampMax e.g: UPROPERTY(Meta = (ClampMax = "1000")) */
	UPROPERTY()
	TOptional<double> ClampMax;

	/** For function parameters, stores the default parameter value */
	UPROPERTY()
	TOptional<FString> DefaultValue;

	/** Original JSON type (EJson cast to uint8) of DefaultValue, used for lossless round-trip */
	UPROPERTY()
	TOptional<uint8> DefaultValueJsonType;
};

/** Cached editor-only function meta-data in a cookable form */
USTRUCT()
struct FModelContextProtocolFunctionMetaData
{
	GENERATED_BODY()

	/** Function description derived from its tooltip / native code comment */
	UPROPERTY()
	TOptional<FText> Description;

	/** Per-property meta data, including inner properties e.g: Person, Person.Name, Person.Age */
	UPROPERTY()
	TMap<FString, FModelContextProtocolPropertyMetaData> PropertyMetaData;

	/** The function's WorldContext meta-data value, if any */
	UPROPERTY()
	FString WorldContext;
};

namespace UE::ModelContextProtocol
{
#if WITH_EDITORONLY_DATA
	/**
	 * Collects editor-only metadata for a UFunction, storing it in cookable form.
	 *
	 * @param Function The function to collect metadata for.
	 * @param PropertyFilter Property filter for schema generation.
	 * @return Collected function metadata.
	 */
	MODELCONTEXTPROTOCOL_API FModelContextProtocolFunctionMetaData CollectFunctionMetaData(const UFunction* Function, const FJsonSchemaPropertyFilter& PropertyFilter);
#endif

	/**
	 * Converts cookable function metadata back into FJsonSchemaEditorMetadata for passing to FJsonSchemaGenerator.
	 *
	 * @param FunctionMetaData The cookable metadata to convert.
	 * @return Engine editor metadata suitable for schema generation.
	 */
	MODELCONTEXTPROTOCOL_API FJsonSchemaEditorMetadata ConvertToCachedEditorMetadata(const FModelContextProtocolFunctionMetaData& FunctionMetaData);
}
