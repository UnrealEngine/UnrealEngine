// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/TypeQueries.h"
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

// Who can access a definition, as SAccessLevel::EKind of the legacy compiler
enum class EAccessLevel : uint8
{
	Public,
	Internal,
	Protected,
	Private,
	Scoped,
	EpicInternal,
};
NESS_REFLECT_ENUM(, EAccessLevel, Public, Internal, Protected, Private, Scoped, EpicInternal);

// As SAccessLevel::KindAsCString: "public", "epic_internal"
const char* ToString(EAccessLevel Level);

// A built-in definition as the table has it
struct FBuiltInTableEntry
{
	// Verse path of the module it is in, as "/Verse.org/Verse"
	uLang::CUTF8String ModulePath;

	uLang::CUTF8String Name;

	EBuiltInKind Kind = EBuiltInKind::TypeAlias;

	// Of a type alias: AliasType is the type it names. False for `string` and `type` so far.
	bool bHasAliasType = false;
	FType AliasType;

	// Of an access level: the level it sets
	EAccessLevel AccessLevel = EAccessLevel::Public;
};
NESS_REFLECT_STRUCT(, FBuiltInTableEntry, void, ModulePath, Name, Kind, bHasAliasType, AliasType, AccessLevel);

struct FBuiltInTable
{
	// Sorted by name
	TArray<FBuiltInTableEntry> Definitions;
};
NESS_REFLECT_STRUCT(, FBuiltInTable, void, Definitions);

// A definition that no source file declares
struct FBuiltInDefinition
{
	// Verse path of the module it is in, as "/Verse.org/Verse"
	uLang::CUTF8String ModulePath;

	uLang::CUTF8String Name;

	EBuiltInKind Kind = EBuiltInKind::TypeAlias;

	// The type a type alias names, null if the definition has none
	TQueryHandle<FType> AliasType;

	// Of an access level: the level it sets
	EAccessLevel AccessLevel = EAccessLevel::Public;
};
NESS_REFLECT_STRUCT(, FBuiltInDefinition, void, ModulePath, Name, Kind, AliasType, AccessLevel);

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
