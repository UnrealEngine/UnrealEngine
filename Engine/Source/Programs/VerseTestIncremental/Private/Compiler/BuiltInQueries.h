// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// What kind a definition is, as CDefinition::EKind of the legacy compiler, in its order.
// A built-in definition is a Class, Data, Function or TypeAlias. An attribute class and an access level are both a class there:
// which class one is, its entry says.
enum class EDefinitionKind : uint8
{
	Class,
	Data,
	Enumeration,
	Enumerator,
	Function,
	Module,
	ModuleAlias,
	TypeAlias,
	TypeVariable,
	Union,
	UnionVariant,
};
NESS_REFLECT_ENUM(, EDefinitionKind, Class, Data, Enumeration, Enumerator, Function, Module, ModuleAlias, TypeAlias, TypeVariable, Union, UnionVariant);

// As DefinitionKindAsCString of the legacy compiler: "class", "type alias", "union variant"
const char* ToString(EDefinitionKind Kind);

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

// Where an attribute class may be used. Each is itself a built-in class, as `attribscope_function` (CSemanticProgram::_attributeScopeFunction),
// and a class has those of the places it may be used at as its attributes.
enum class EAttributeScope : uint8
{
	Attribute,
	Specifier,
	Module,
	Class,
	Struct,
	Data,
	Function,
	Enum,
	Union,
	Enumerator,
	AttributeClass,
	Interface,
	Identifier,
	Expression,
	ClassMacro,
	StructMacro,
	InterfaceMacro,
	EnumMacro,
	Var,
	NameScope,
	Effect,
	TypeDefinition,
	ScopedDefinition,
	SuperType,
};
NESS_REFLECT_ENUM(, EAttributeScope, Attribute, Specifier, Module, Class, Struct, Data, Function, Enum, Union, Enumerator, AttributeClass, Interface, Identifier, Expression, ClassMacro, StructMacro, InterfaceMacro, EnumMacro, Var, NameScope, Effect, TypeDefinition, ScopedDefinition, SuperType);

// The name of the scope's class: "attribscope_function", "attribscope_attribclass"
const char* ToString(EAttributeScope Scope);

// What the legacy compiler itself defines of one name in one module or class, which no source file declares
struct FBuiltInDefinition
{
	// Verse path of the module it is in, as "/Verse.org/Verse", or of the class a data member is in, as "/Verse.org/Verse/deprecated"
	uLang::CUTF8String ModulePath;

	uLang::CUTF8String Name;

	EDefinitionKind Kind = EDefinitionKind::Class;

	// How many definitions the name has: `operator'+'` is three functions
	int32 NumDefinitions = 1;

	// The type a type alias names, null if the definition has none
	TQueryHandle<FType> AliasType;

	// Who can access the definition itself: `native` is epic_internal
	// TODO: of a function it is not set, as each function of the name has its own
	EAccessLevel DefinitionAccess = EAccessLevel::Public;

	// Of a class: its superclass, null if it has none. Every one but `attribute` has `attribute`.
	TQueryHandle<FBuiltInDefinition> Super;

	// Of a class: where it may be used, in the order the legacy compiler gives them. `predicts` has one twice, as it does there.
	TArray<EAttributeScope> AttributeScopes;

	// Of a class: its data members, in the legacy compiler's order. Each is a definition of its own, which is in no module.
	TArray<TQueryHandle<FBuiltInDefinition>> Members;

	// Of a data member of a class: its type, and that it has a default value
	// TODO: the value; the type of data in a module (`Inf`), which is null; who can access a member, which is not set
	TQueryHandle<FType> Type;
	bool bHasDefault = false;

	// TODO: of a function, its signatures
};
NESS_REFLECT_STRUCT(, FBuiltInDefinition, void, ModulePath, Name, Kind, NumDefinitions, AliasType, DefinitionAccess, Super, AttributeScopes, Members, Type, bHasDefault);

// One definition of the table
struct FBuiltInEntry
{
	uLang::CUTF8String ModulePath;
	uLang::CUTF8String Name;

	// Its identity is its module and name. It changes only when that one definition does.
	TQueryHandle<FBuiltInDefinition> Definition;
};
NESS_REFLECT_STRUCT(, FBuiltInEntry, void, ModulePath, Name, Definition);

struct FBuiltInTable
{
	// Sorted by module path, then by name
	TArray<FBuiltInEntry> Entries;

	// The classes that set who can access a definition, as CSemanticProgram::_publicClass of the legacy compiler.
	// A definition is one of them if its handle is one of these.
	TQueryHandle<FBuiltInDefinition> PublicClass;
	TQueryHandle<FBuiltInDefinition> ProtectedClass;
	TQueryHandle<FBuiltInDefinition> PrivateClass;
	TQueryHandle<FBuiltInDefinition> InternalClass;
	TQueryHandle<FBuiltInDefinition> ScopedClass;
	TQueryHandle<FBuiltInDefinition> EpicInternalClass;
};
NESS_REFLECT_STRUCT(, FBuiltInTable, void, Entries, PublicClass, ProtectedClass, PrivateClass, InternalClass, ScopedClass, EpicInternalClass);

// The level Definition sets, if it is one of the table's access level classes. Opens no handle.
bool FindAccessLevel(const FBuiltInTable& Table, const TQueryHandle<FBuiltInDefinition>& Definition, EAccessLevel& OutLevel);

// The modules the built-in definitions are in
struct FBuiltInModule
{
	// Verse path of the module all but `available` are in, which every program uses: "/Verse.org/Verse"
	uLang::CUTF8String Path;

	// Verse path of the module `available` is in: "/Verse.org/Native"
	uLang::CUTF8String NativePath;
};
NESS_REFLECT_STRUCT(, FBuiltInModule, void, Path, NativePath);

// For the registration of a query that needs to know the modules: a query reads it as its data, with GetQueryData.
FBuiltInModule MakeBuiltInModule();

// Every name the legacy compiler itself defines (CSemanticProgram::PopulateCoreAPI), each with a handle of its own that has its kind
// and how many definitions it has. A type alias has the handle of its type. The table names the handles of the access levels.
// A data member of a class has a handle too, which its class has. The output changes only when a name of a module is added or taken away.
// Opens no handle.
void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle);

// As "(/Verse.org/Verse:)int". Reads the definition alone.
uLang::CUTF8String GetQualifiedName(const FBuiltInDefinition& Definition);
