// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/BuiltInQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include <initializer_list>
#include <limits>

// 1 - initial version
// 2 - an entry of a type alias has the type it names
// 3 - an entry of an access level has the level it sets
// 4 - `string` and `type` have their type, its parts as values
// 5 - makes the table itself, each type alias with the handle of its type
// 6 - has every name the legacy compiler defines, each with the legacy compiler's kind of definition and how many it has; `available` is in /Verse.org/Native
// 7 - the kind is one of every kind of definition the legacy compiler has
// 8 - makes a handle for each definition and outputs those with their names; there is no BuiltInDefinitionQuery
// 9 - a definition has who can access it; a class has its superclass and where it may be used
// 10 - the table names the handles of the access level classes; a definition does not say it sets a level
// 11 - a class has its data members, each a definition with its type
static constexpr uint32 GBuiltInTableQueryVersion = 11;

// What BuiltInTableQuery makes a handle for
struct FBuiltInDefinitionKey
{
	uLang::CUTF8String ModulePath;
	uLang::CUTF8String Name;
};
NESS_REFLECT_STRUCT(, FBuiltInDefinitionKey, void, ModulePath, Name);

FBuiltInModule MakeBuiltInModule()
{
	return FBuiltInModule{"/Verse.org/Verse", "/Verse.org/Native"};
}

static void RegisterBuiltInQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&BuiltInTableQuery, "BuiltInTableQuery")
		.AddVersion(GBuiltInTableQueryVersion)
		.AddData(MakeBuiltInModule());
}
static const FQueryRegistrar GBuiltInQueriesRegistrar(&RegisterBuiltInQueries);

const char* ToString(EDefinitionKind Kind)
{
	switch (Kind)
	{
	case EDefinitionKind::Class: return "class";
	case EDefinitionKind::Data: return "data";
	case EDefinitionKind::Enumeration: return "enumeration";
	case EDefinitionKind::Enumerator: return "enumerator";
	case EDefinitionKind::Function: return "function";
	case EDefinitionKind::Module: return "module";
	case EDefinitionKind::ModuleAlias: return "module alias";
	case EDefinitionKind::TypeAlias: return "type alias";
	case EDefinitionKind::TypeVariable: return "type variable";
	case EDefinitionKind::Union: return "union";
	case EDefinitionKind::UnionVariant: return "union variant";
	}
	return "";
}

const char* ToString(EAttributeScope Scope)
{
	switch (Scope)
	{
	case EAttributeScope::Attribute: return "attribscope_attribute";
	case EAttributeScope::Specifier: return "attribscope_specifier";
	case EAttributeScope::Module: return "attribscope_module";
	case EAttributeScope::Class: return "attribscope_class";
	case EAttributeScope::Struct: return "attribscope_struct";
	case EAttributeScope::Data: return "attribscope_data";
	case EAttributeScope::Function: return "attribscope_function";
	case EAttributeScope::Enum: return "attribscope_enum";
	case EAttributeScope::Union: return "attribscope_union";
	case EAttributeScope::Enumerator: return "attribscope_enumerator";
	case EAttributeScope::AttributeClass: return "attribscope_attribclass";
	case EAttributeScope::Interface: return "attribscope_interface";
	case EAttributeScope::Identifier: return "attribscope_identifier";
	case EAttributeScope::Expression: return "attribscope_expression";
	case EAttributeScope::ClassMacro: return "attribscope_classmacro";
	case EAttributeScope::StructMacro: return "attribscope_structmacro";
	case EAttributeScope::InterfaceMacro: return "attribscope_interfacemacro";
	case EAttributeScope::EnumMacro: return "attribscope_enummacro";
	case EAttributeScope::Var: return "attribscope_var";
	case EAttributeScope::NameScope: return "attribscope_name";
	case EAttributeScope::Effect: return "attribscope_effect";
	case EAttributeScope::TypeDefinition: return "attribscope_typedefinition";
	case EAttributeScope::ScopedDefinition: return "attribscope_scopeddefinition";
	case EAttributeScope::SuperType: return "attribscope_supertype";
	}
	return "";
}

const char* ToString(EAccessLevel Level)
{
	switch (Level)
	{
	case EAccessLevel::Public: return "public";
	case EAccessLevel::Internal: return "internal";
	case EAccessLevel::Protected: return "protected";
	case EAccessLevel::Private: return "private";
	case EAccessLevel::Scoped: return "scoped";
	case EAccessLevel::EpicInternal: return "epic_internal";
	}
	return "";
}

// The global type aliases, the attribute classes with the access levels among them, the data definitions, and the functions and operators
void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle)
{
	const uLang::CUTF8String VersePath = Context.GetQueryData<FBuiltInModule>()->Path;
	const uLang::CUTF8String NativePath = Context.GetQueryData<FBuiltInModule>()->NativePath;

	TArray<FBuiltInDefinition> Definitions;

	const auto Add = [&Definitions](const uLang::CUTF8String& ModulePath, const char* Name, EDefinitionKind Kind, int32 NumDefinitions = 1) -> FBuiltInDefinition&
	{
		FBuiltInDefinition& Definition = Definitions.AddDefaulted_GetRef();
		Definition.ModulePath = ModulePath;
		Definition.Name = Name;
		Definition.Kind = Kind;
		Definition.NumDefinitions = NumDefinitions;
		return Definition;
	};

	const auto OfKind = [&Context](ETypeKind Kind) -> TQueryHandle<FType>
	{
		return Context.Execute(GlobalTypeQuery, Kind);
	};
	const auto AddTypeAlias = [&Add, &VersePath](const char* Name, const TQueryHandle<FType>& Type)
	{
		Add(VersePath, Name, EDefinitionKind::TypeAlias).AliasType = Type;
	};

	AddTypeAlias("false", OfKind(ETypeKind::False));
	AddTypeAlias("true", OfKind(ETypeKind::True));
	AddTypeAlias("void", OfKind(ETypeKind::Void));
	AddTypeAlias("any", OfKind(ETypeKind::Any));
	AddTypeAlias("comparable", OfKind(ETypeKind::Comparable));
	AddTypeAlias("logic", OfKind(ETypeKind::Logic));
	AddTypeAlias("rational", OfKind(ETypeKind::Rational));
	AddTypeAlias("char", OfKind(ETypeKind::Char8));
	AddTypeAlias("char32", OfKind(ETypeKind::Char32));

	// No bounds
	const TQueryHandle<FType> IntType = Context.Execute(IntTypeQuery, FIntBound{}, FIntBound{});
	AddTypeAlias("int", IntType);

	// Negative infinity to NaN, as _floatType of the legacy compiler
	AddTypeAlias("float", Context.Execute(FloatTypeQuery, -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()));

	const TQueryHandle<FType> StringType = Context.Execute(ArrayTypeQuery, OfKind(ETypeKind::Char8));
	AddTypeAlias("string", StringType);
	AddTypeAlias("type", Context.Execute(TypeTypeQuery, OfKind(ETypeKind::False), OfKind(ETypeKind::Any)));

	// The class every other built-in class has as its superclass: its handle is made first, for them to hold
	const uLang::CUTF8String AttributeName("attribute");
	const TOutputHandle<FBuiltInDefinition> AttributeClass = Context.CreateHandle<FBuiltInDefinition>(FBuiltInDefinitionKey{VersePath, AttributeName});

	// A class as CreateAttributeClass of PopulateCoreAPI makes it, with the AddAttributeClass calls that follow it:
	// who can access the class, and where it may be used, in the legacy compiler's order. A copy, which `semacompare` checks.
	using S = EAttributeScope;
	const auto AddClass = [&Add, &AttributeClass](const uLang::CUTF8String& ModulePath, const char* Name, EAccessLevel DefinitionAccess, std::initializer_list<EAttributeScope> Scopes) -> FBuiltInDefinition&
	{
		FBuiltInDefinition& Definition = Add(ModulePath, Name, EDefinitionKind::Class);
		Definition.DefinitionAccess = DefinitionAccess;
		Definition.Super = AttributeClass;
		Definition.AttributeScopes.Append(Scopes);
		return Definition;
	};
	AddClass(VersePath, AttributeName.AsCString(), EAccessLevel::EpicInternal, {}).Super = TQueryHandle<FBuiltInDefinition>();

	// As CreateDataDefinition on a class of PopulateCoreAPI, each of which is given a default value
	const auto AddMember = [&Context](FBuiltInDefinition& Class, const char* Name, const TQueryHandle<FType>& Type)
	{
		FBuiltInDefinition Member;
		Member.ModulePath = uLang::CUTF8String("%s/%s", Class.ModulePath.AsCString(), Class.Name.AsCString());
		Member.Name = Name;
		Member.Kind = EDefinitionKind::Data;
		Member.Type = Type;
		Member.bHasDefault = true;

		const TOutputHandle<FBuiltInDefinition> Handle = Context.CreateHandle<FBuiltInDefinition>(FBuiltInDefinitionKey{Member.ModulePath, Member.Name});
		Handle.Finalize(MoveTemp(Member));
		Class.Members.Add(Handle);
	};

	// As MakeAccessLevelAttributeClass, with the scopes of AddStandardAccessLevelAttributes
	const auto AddAccessLevel = [&AddClass, &VersePath](const char* Name, EAccessLevel DefinitionAccess)
	{
		AddClass(VersePath, Name, DefinitionAccess,
			{S::Module, S::Class, S::Struct, S::Function, S::Data, S::Enum, S::Enumerator, S::Union, S::AttributeClass, S::Interface, S::NameScope, S::TypeDefinition, S::ClassMacro, S::StructMacro, S::InterfaceMacro, S::EnumMacro, S::Var, S::Specifier, S::ScopedDefinition});
	};
	AddAccessLevel("public", EAccessLevel::Public);
	AddAccessLevel("protected", EAccessLevel::Public);
	AddAccessLevel("private", EAccessLevel::Public);
	AddAccessLevel("internal", EAccessLevel::Public);
	AddAccessLevel("scoped", EAccessLevel::Public);
	AddAccessLevel("epic_internal", EAccessLevel::EpicInternal);

	AddClass(VersePath, "abstract", EAccessLevel::Public, {S::ClassMacro, S::Class, S::Specifier});
	AddClass(VersePath, "allocates", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	AddClass(VersePath, "attribscope_attribclass", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_attribute", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_class", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_classmacro", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_data", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_effect", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_enum", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_enumerator", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_enummacro", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_expression", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_function", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_identifier", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_interface", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_interfacemacro", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_module", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_name", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_scopeddefinition", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_specifier", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_struct", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_structmacro", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_supertype", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_typedefinition", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "attribscope_union", EAccessLevel::EpicInternal, {});
	AddClass(VersePath, "attribscope_var", EAccessLevel::EpicInternal, {});
	AddClass(VersePath, "castable", EAccessLevel::Public, {S::Class, S::ClassMacro, S::Interface, S::InterfaceMacro});
	AddClass(VersePath, "closed", EAccessLevel::Public, {S::Function, S::Enum, S::EnumMacro, S::Effect, S::Specifier, S::Union});
	AddClass(VersePath, "computes", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier, S::Union});
	AddClass(VersePath, "concrete", EAccessLevel::Public, {S::Class, S::ClassMacro, S::Struct, S::StructMacro, S::Specifier});
	AddClass(VersePath, "constructor", EAccessLevel::Public, {S::Function, S::NameScope, S::Identifier, S::Specifier});
	AddClass(VersePath, "converges", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier, S::Union});
	AddClass(VersePath, "customattribhandler", EAccessLevel::EpicInternal, {S::AttributeClass, S::Attribute});
	AddClass(VersePath, "decides", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	FBuiltInDefinition& Deprecated = AddClass(VersePath, "deprecated", EAccessLevel::EpicInternal, {S::Class, S::Struct, S::Data, S::Function, S::Enum, S::Enumerator, S::Interface, S::Attribute, S::TypeDefinition, S::Module});
	AddMember(Deprecated, "Message", StringType);
	AddMember(Deprecated, "DiscontinuedAtFNVersion", IntType);
	AddClass(VersePath, "experimental", EAccessLevel::EpicInternal, {S::Class, S::Struct, S::Data, S::Function, S::Enum, S::Enumerator, S::Interface, S::TypeDefinition, S::Attribute, S::Module});
	AddClass(VersePath, "expose_to_web_data_sync_service_reads", EAccessLevel::EpicInternal, {S::Data, S::Attribute});
	AddClass(VersePath, "expose_to_web_data_sync_service_writes", EAccessLevel::EpicInternal, {S::Data, S::Attribute});
	AddClass(VersePath, "final", EAccessLevel::Public, {S::Function, S::Data, S::Class, S::ClassMacro, S::NameScope, S::Specifier, S::Union});
	AddClass(VersePath, "final_super", EAccessLevel::Public, {S::Class, S::ClassMacro});
	AddClass(VersePath, "final_super_base", EAccessLevel::EpicInternal, {S::Class, S::ClassMacro, S::Interface, S::InterfaceMacro});
	AddClass(VersePath, "getter_attribute", EAccessLevel::EpicInternal, {S::Data, S::NameScope, S::Specifier});
	AddClass(VersePath, "ignore_unreachable", EAccessLevel::EpicInternal, {S::Expression, S::Attribute});
	AddClass(VersePath, "intrinsic", EAccessLevel::Private, {S::Function, S::Specifier});
	AddClass(VersePath, "localizes", EAccessLevel::Public, {S::NameScope, S::Data, S::Specifier, S::Function});
	AddClass(VersePath, "module_scoped_var_weak_map_key", EAccessLevel::EpicInternal, {S::Class, S::ClassMacro, S::Specifier});
	AddClass(VersePath, "native", EAccessLevel::EpicInternal, {S::Class, S::Struct, S::Function, S::Data, S::Enum, S::Enumerator, S::AttributeClass, S::Interface, S::NameScope, S::TypeDefinition, S::Specifier});
	AddClass(VersePath, "native_callable", EAccessLevel::EpicInternal, {S::Function, S::NameScope, S::Specifier});
	AddClass(VersePath, "open", EAccessLevel::Public, {S::Enum, S::EnumMacro, S::Union});
	AddClass(VersePath, "override", EAccessLevel::Public, {S::Function, S::Data, S::NameScope, S::Specifier});
	AddClass(VersePath, "persistable", EAccessLevel::Public, {S::Class, S::ClassMacro, S::Struct, S::StructMacro, S::Enum, S::EnumMacro, S::Specifier, S::Union});
	AddClass(VersePath, "persistent", EAccessLevel::EpicInternal, {S::Class, S::ClassMacro, S::Struct, S::StructMacro, S::Specifier});
	AddClass(VersePath, "predicts", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier, S::Data, S::NameScope, S::Specifier});
	AddClass(VersePath, "predicts_compatible", EAccessLevel::EpicInternal, {S::Class});
	AddClass(VersePath, "predicts_extern", EAccessLevel::EpicInternal, {S::Data});
	AddClass(VersePath, "reads", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	AddClass(VersePath, "rtfm_always_open", EAccessLevel::EpicInternal, {S::Function});
	AddClass(VersePath, "setter_attribute", EAccessLevel::EpicInternal, {S::Data, S::NameScope, S::Specifier});
	AddClass(VersePath, "suspends", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	AddClass(VersePath, "transacts", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	AddClass(VersePath, "uht_comparable", EAccessLevel::EpicInternal, {S::Struct, S::StructMacro});
	AddClass(VersePath, "unique", EAccessLevel::Public, {S::Class, S::ClassMacro, S::Interface, S::InterfaceMacro, S::Specifier});
	AddClass(VersePath, "varies", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	AddClass(VersePath, "vm_no_effect_token", EAccessLevel::EpicInternal, {S::Function});
	AddClass(VersePath, "writes", EAccessLevel::Public, {S::Function, S::Class, S::Interface, S::Struct, S::AttributeClass, S::Effect, S::Specifier});
	FBuiltInDefinition& Available = AddClass(NativePath, "available", EAccessLevel::EpicInternal, {S::Class, S::Struct, S::Data, S::Function, S::Enum, S::Enumerator, S::Interface, S::Attribute, S::TypeDefinition, S::SuperType, S::Module});
	AddMember(Available, "MinUploadedAtFNVersion", IntType);

	// What follows is a copy of the names of PopulateCoreAPI, which `semacompare` checks: by name, kind and count only.

	for (const char* Name : {"Inf", "NaN"})
	{
		Add(VersePath, Name, EDefinitionKind::Data);
	}

	// The functions and operators, each with how many functions the name has
	struct FFunctionName
	{
		const char* Name;
		int32 NumDefinitions;
	};
	const FFunctionName Functions[] = {
		{"Abs", 2},
		{"BitAnd", 1},
		{"BitNot", 1},
		{"BitOr", 1},
		{"BitShiftLeft", 1},
		{"BitShiftRight", 1},
		{"BitXor", 1},
		{"Ceil", 1},
		{"ConcatenateMaps", 1},
		{"FitsInPlayerMap", 1},
		{"Floor", 1},
		{"InitializerSelf", 1},
		{"MakeRationalFromInt", 1},
		{"RemoveKey", 1},
		{"UnsafeCast", 1},
		{"getter", 1},
		{"operator'()'", 7},
		{"operator'*'", 4},
		{"operator'*='", 2},
		{"operator'+'", 3},
		{"operator'+='", 3},
		{"operator'-'", 2},
		{"operator'-='", 2},
		{"operator'.BitsToFloat'", 1},
		{"operator'.ToAsciiChar32'", 1},
		{"operator'.ToBits'", 1},
		{"operator'.ToChar'", 1},
		{"operator'.ToChar32'", 1},
		{"operator'.ToChars'", 1},
		{"operator'.ToCodePoint'", 1},
		{"operator'.ToCodeUnit'", 1},
		{"operator'/'", 2},
		{"operator'/='", 1},
		{"operator'<'", 2},
		{"operator'<='", 2},
		{"operator'<>'", 1},
		{"operator'='", 1},
		{"operator'>'", 2},
		{"operator'>='", 2},
		{"operator'?'", 2},
		{"operator'array.Length'", 1},
		{"operator'map.Length'", 1},
		{"prefix'-'", 2},
		{"setter", 1},
		{"weak_map", 1},
	};
	for (const FFunctionName& Function : Functions)
	{
		Add(VersePath, Function.Name, EDefinitionKind::Function, Function.NumDefinitions);
	}

	Definitions.Sort([](const FBuiltInDefinition& A, const FBuiltInDefinition& B)
	{
		return A.ModulePath != B.ModulePath ? A.ModulePath < B.ModulePath : A.Name < B.Name;
	});

	// A definition's handle is keyed by its module and name
	for (int32 Index = 1; Index < Definitions.Num(); ++Index)
	{
		const FBuiltInDefinition& Previous = Definitions[Index - 1];
		const FBuiltInDefinition& Definition = Definitions[Index];
		checkf(Previous.ModulePath != Definition.ModulePath || Previous.Name != Definition.Name, TEXT("The built-in table has %hs twice"), GetQualifiedName(Definition).AsCString());
	}

	FBuiltInTable Table;
	for (FBuiltInDefinition& Definition : Definitions)
	{
		FBuiltInEntry& Entry = Table.Entries.AddDefaulted_GetRef();
		Entry.ModulePath = Definition.ModulePath;
		Entry.Name = Definition.Name;

		const bool bAttributeClass = Definition.ModulePath == VersePath && Definition.Name == AttributeName;
		const TOutputHandle<FBuiltInDefinition> Handle = bAttributeClass ? AttributeClass
			: Context.CreateHandle<FBuiltInDefinition>(FBuiltInDefinitionKey{Definition.ModulePath, Definition.Name});
		Handle.Finalize(MoveTemp(Definition));
		Entry.Definition = Handle;
	}

	const auto FindClass = [&Table, &VersePath](const char* Name)
	{
		const FBuiltInEntry* Entry = Table.Entries.FindByPredicate([&VersePath, Name](const FBuiltInEntry& Listed) { return Listed.ModulePath == VersePath && Listed.Name == Name; });
		checkf(Entry, TEXT("The built-in table has no %hs"), Name);
		return Entry->Definition;
	};
	Table.PublicClass = FindClass("public");
	Table.ProtectedClass = FindClass("protected");
	Table.PrivateClass = FindClass("private");
	Table.InternalClass = FindClass("internal");
	Table.ScopedClass = FindClass("scoped");
	Table.EpicInternalClass = FindClass("epic_internal");

	OutHandle.Finalize(MoveTemp(Table));
}

bool FindAccessLevel(const FBuiltInTable& Table, const TQueryHandle<FBuiltInDefinition>& Definition, EAccessLevel& OutLevel)
{
	const TPair<const TQueryHandle<FBuiltInDefinition>&, EAccessLevel> Classes[] = {
		{Table.PublicClass, EAccessLevel::Public},
		{Table.ProtectedClass, EAccessLevel::Protected},
		{Table.PrivateClass, EAccessLevel::Private},
		{Table.InternalClass, EAccessLevel::Internal},
		{Table.ScopedClass, EAccessLevel::Scoped},
		{Table.EpicInternalClass, EAccessLevel::EpicInternal},
	};
	for (const TPair<const TQueryHandle<FBuiltInDefinition>&, EAccessLevel>& Class : Classes)
	{
		if (Class.Key == Definition)
		{
			OutLevel = Class.Value;
			return true;
		}
	}
	return false;
}


uLang::CUTF8String GetQualifiedName(const FBuiltInDefinition& Definition)
{
	return uLang::CUTF8String("(%s:)%s", Definition.ModulePath.AsCString(), Definition.Name.AsCString());
}
