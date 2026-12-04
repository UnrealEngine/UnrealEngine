// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

enum class EBuiltInKind : uint8
{
	// A name of a type, as `int`
	TypeAlias,

	// An attribute class that sets who can access a definition, as `public`
	AccessLevel,
};
NESS_REFLECT_ENUM(, EBuiltInKind, TypeAlias, AccessLevel);

const char* ToString(EBuiltInKind Kind);

// A definition that no source file declares
struct FBuiltInDefinition
{
	// Verse path of the module it is in, as "/Verse.org/Verse"
	uLang::CUTF8String ModulePath;

	uLang::CUTF8String Name;

	EBuiltInKind Kind = EBuiltInKind::TypeAlias;
};
NESS_REFLECT_STRUCT(, FBuiltInDefinition, void, ModulePath, Name, Kind);

struct FBuiltInTable
{
	// Sorted by name
	TArray<FBuiltInDefinition> Definitions;
};
NESS_REFLECT_STRUCT(, FBuiltInTable, void, Definitions);

// The module every built-in definition is in
struct FBuiltInModule
{
	// Verse path
	uLang::CUTF8String Path;
};
NESS_REFLECT_STRUCT(, FBuiltInModule, void, Path);

// For the registration of a query that needs to know the module: a query reads it as its data, with GetQueryData.
FBuiltInModule MakeBuiltInModule();

// Every built-in definition. Reads the table its registration has, and nothing else.
void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle);

// The built-in definition named Name, which there must be.
// Its handle is the definition's identity: it changes only when that one definition does.
void BuiltInDefinitionQuery(IQueryContext& Context, TOutputHandle<FBuiltInDefinition> OutHandle, uLang::CUTF8String Name);

// As "(/Verse.org/Verse:)int". Reads the definition alone.
uLang::CUTF8String GetQualifiedName(const FBuiltInDefinition& Definition);
