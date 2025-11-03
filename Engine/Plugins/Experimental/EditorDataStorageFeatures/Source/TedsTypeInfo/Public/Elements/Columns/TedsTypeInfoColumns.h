// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "TedsTypeInfoColumns.generated.h"

// Type Info Columns Start
USTRUCT(meta = (DisplayName = "Row is a type"))
struct FDataStorageTypeInfoTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Row type is a class"))
struct FDataStorageClassTypeInfoTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Row type is a struct"))
struct FDataStorageStructTypeInfoTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Row type is an Interface"))
struct FDataStorageTypeInfoInterfaceTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Row type is a Verse type"))
struct FDataStorageVerseTypeInfoTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Verse type access level", EditorDataStorage_DynamicColumnTemplate))
struct FDataStorageVerseTypeInfoAccessLevel : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Row type has unknown properties"))
struct FDataStorageHasUnknownPropertiesTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
// Type Info Columns End

// Property Info Columns Start
USTRUCT(meta = (DisplayName = "Property Name"))
struct FDataStoragePropertyNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable, Sortable))
	FText PropertyName;
};

USTRUCT(meta = (DisplayName = "Property Owner Type Row Handle"))
struct FDataStoragePropertyOwnerTypeRowHandleColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UE::Editor::DataStorage::RowHandle PropertyOwnerTypeRowHandle = UE::Editor::DataStorage::InvalidRowHandle;
};

USTRUCT(meta = (DisplayName = "Property Type Name"))
struct FDataStoragePropertyTypeNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable, Sortable))
	FText PropertyTypeName;
};

USTRUCT(meta = (DisplayName = "Property Type Name Info"))
struct FDataStoragePropertyTypeNameInfoColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UE::FPropertyTypeName PropertyTypeNameInfo;
};

USTRUCT(meta = (DisplayName = "Row is a property"))
struct FDataStoragePropertyInfoTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
// Property Info Columns End

namespace UE::Editor::DataStorage
{
	// Type Info Columns Start
	using FTypeInfoTag = FDataStorageTypeInfoTag;
	using FClassTypeInfoTag = FDataStorageClassTypeInfoTag;
	using FStructTypeInfoTag = FDataStorageStructTypeInfoTag;
	using FTypeInfoInterfaceTag = FDataStorageTypeInfoInterfaceTag;
	using FVerseTypeInfoTag = FDataStorageVerseTypeInfoTag;
	using FVerseTypeInfoAccessLevel = FDataStorageVerseTypeInfoAccessLevel;
	using FHasUnknownPropertiesTag = FDataStorageHasUnknownPropertiesTag;
	// Type Info Tags End

	// Property Info Columns Start
	using FPropertyNameColumn = FDataStoragePropertyNameColumn;
	using FPropertyOwnerTypeRowHandleColumn = FDataStoragePropertyOwnerTypeRowHandleColumn;
	using FPropertyTypeNameColumn = FDataStoragePropertyTypeNameColumn;
	using FPropertyTypeNameInfoColumn = FDataStoragePropertyTypeNameInfoColumn;
	using FPropertyInfoTag = FDataStoragePropertyInfoTag;
	// Property Info Tags End
}

namespace UE::Editor::DataStorage::TypeInfo
{
	static const FName TypeMappingDomain = "TypeMappingDomain";
}