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
// 12 - a definition has its attribute classes as handles, which of a class are where it may be used; `Inf` and `NaN` have their type
static constexpr uint32 GBuiltInTableQueryVersion = 12;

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

	// The handle of a definition of a module, made when it is first asked for: a definition can have one before it is filled in.
	// `attribscope_attribclass` has its own.
	struct FMadeHandle
	{
		uLang::CUTF8String ModulePath;
		uLang::CUTF8String Name;
		TOutputHandle<FBuiltInDefinition> Handle;
	};
	TArray<FMadeHandle> MadeHandles;
	const auto GetHandle = [&Context, &MadeHandles](const uLang::CUTF8String& ModulePath, const uLang::CUTF8String& Name) -> TOutputHandle<FBuiltInDefinition>
	{
		if (const FMadeHandle* Made = MadeHandles.FindByPredicate([&ModulePath, &Name](const FMadeHandle& Listed) { return Listed.ModulePath == ModulePath && Listed.Name == Name; }))
		{
			return Made->Handle;
		}
		const TOutputHandle<FBuiltInDefinition> Handle = Context.CreateHandle<FBuiltInDefinition>(FBuiltInDefinitionKey{ModulePath, Name});
		MadeHandles.Add(FMadeHandle{ModulePath, Name, Handle});
		return Handle;
	};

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

	// The class every other built-in class has as its superclass
	const TQueryHandle<FBuiltInDefinition> AttributeClass = GetHandle(VersePath, "attribute");

	// Where an attribute class may be used, as CSemanticProgram::_attributeScopeFunction of the legacy compiler
	const TQueryHandle<FBuiltInDefinition> ScopeAttribute = GetHandle(VersePath, "attribscope_attribute");
	const TQueryHandle<FBuiltInDefinition> ScopeSpecifier = GetHandle(VersePath, "attribscope_specifier");
	const TQueryHandle<FBuiltInDefinition> ScopeModule = GetHandle(VersePath, "attribscope_module");
	const TQueryHandle<FBuiltInDefinition> ScopeClass = GetHandle(VersePath, "attribscope_class");
	const TQueryHandle<FBuiltInDefinition> ScopeStruct = GetHandle(VersePath, "attribscope_struct");
	const TQueryHandle<FBuiltInDefinition> ScopeData = GetHandle(VersePath, "attribscope_data");
	const TQueryHandle<FBuiltInDefinition> ScopeFunction = GetHandle(VersePath, "attribscope_function");
	const TQueryHandle<FBuiltInDefinition> ScopeEnum = GetHandle(VersePath, "attribscope_enum");
	const TQueryHandle<FBuiltInDefinition> ScopeUnion = GetHandle(VersePath, "attribscope_union");
	const TQueryHandle<FBuiltInDefinition> ScopeEnumerator = GetHandle(VersePath, "attribscope_enumerator");
	const TQueryHandle<FBuiltInDefinition> ScopeAttributeClass = GetHandle(VersePath, "attribscope_attribclass");
	const TQueryHandle<FBuiltInDefinition> ScopeInterface = GetHandle(VersePath, "attribscope_interface");
	const TQueryHandle<FBuiltInDefinition> ScopeIdentifier = GetHandle(VersePath, "attribscope_identifier");
	const TQueryHandle<FBuiltInDefinition> ScopeExpression = GetHandle(VersePath, "attribscope_expression");
	const TQueryHandle<FBuiltInDefinition> ScopeClassMacro = GetHandle(VersePath, "attribscope_classmacro");
	const TQueryHandle<FBuiltInDefinition> ScopeStructMacro = GetHandle(VersePath, "attribscope_structmacro");
	const TQueryHandle<FBuiltInDefinition> ScopeInterfaceMacro = GetHandle(VersePath, "attribscope_interfacemacro");
	const TQueryHandle<FBuiltInDefinition> ScopeEnumMacro = GetHandle(VersePath, "attribscope_enummacro");
	const TQueryHandle<FBuiltInDefinition> ScopeVar = GetHandle(VersePath, "attribscope_var");
	const TQueryHandle<FBuiltInDefinition> ScopeName = GetHandle(VersePath, "attribscope_name");
	const TQueryHandle<FBuiltInDefinition> ScopeEffect = GetHandle(VersePath, "attribscope_effect");
	const TQueryHandle<FBuiltInDefinition> ScopeTypeDefinition = GetHandle(VersePath, "attribscope_typedefinition");
	const TQueryHandle<FBuiltInDefinition> ScopeScopedDefinition = GetHandle(VersePath, "attribscope_scopeddefinition");
	const TQueryHandle<FBuiltInDefinition> ScopeSuperType = GetHandle(VersePath, "attribscope_supertype");

	// A class as CreateAttributeClass of PopulateCoreAPI makes it, with the AddAttributeClass calls that follow it, in their order:
	// who can access the class, and the attribute classes it has. A copy, which `semacompare` checks.
	const auto AddClass = [&Add, &AttributeClass](const uLang::CUTF8String& ModulePath, const char* Name, EAccessLevel DefinitionAccess, std::initializer_list<TQueryHandle<FBuiltInDefinition>> Attributes) -> FBuiltInDefinition&
	{
		FBuiltInDefinition& Definition = Add(ModulePath, Name, EDefinitionKind::Class);
		Definition.DefinitionAccess = DefinitionAccess;
		Definition.Super = AttributeClass;
		Definition.Attributes.Append(Attributes);
		return Definition;
	};
	AddClass(VersePath, "attribute", EAccessLevel::EpicInternal, {}).Super = TQueryHandle<FBuiltInDefinition>();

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
	const auto AddAccessLevel = [&](const char* Name, EAccessLevel DefinitionAccess)
	{
		AddClass(VersePath, Name, DefinitionAccess,
			{ScopeModule, ScopeClass, ScopeStruct, ScopeFunction, ScopeData, ScopeEnum, ScopeEnumerator, ScopeUnion, ScopeAttributeClass, ScopeInterface, ScopeName, ScopeTypeDefinition, ScopeClassMacro, ScopeStructMacro, ScopeInterfaceMacro, ScopeEnumMacro, ScopeVar, ScopeSpecifier, ScopeScopedDefinition});
	};
	AddAccessLevel("public", EAccessLevel::Public);
	AddAccessLevel("protected", EAccessLevel::Public);
	AddAccessLevel("private", EAccessLevel::Public);
	AddAccessLevel("internal", EAccessLevel::Public);
	AddAccessLevel("scoped", EAccessLevel::Public);
	AddAccessLevel("epic_internal", EAccessLevel::EpicInternal);

	AddClass(VersePath, "abstract", EAccessLevel::Public, {ScopeClassMacro, ScopeClass, ScopeSpecifier});
	AddClass(VersePath, "allocates", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	AddClass(VersePath, "attribscope_attribclass", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_attribute", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_class", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_classmacro", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_data", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_effect", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_enum", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_enumerator", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_enummacro", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_expression", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_function", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_identifier", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_interface", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_interfacemacro", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_module", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_name", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_scopeddefinition", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_specifier", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_struct", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_structmacro", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_supertype", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_typedefinition", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "attribscope_union", EAccessLevel::EpicInternal, {});
	AddClass(VersePath, "attribscope_var", EAccessLevel::EpicInternal, {});
	AddClass(VersePath, "castable", EAccessLevel::Public, {ScopeClass, ScopeClassMacro, ScopeInterface, ScopeInterfaceMacro});
	AddClass(VersePath, "closed", EAccessLevel::Public, {ScopeFunction, ScopeEnum, ScopeEnumMacro, ScopeEffect, ScopeSpecifier, ScopeUnion});
	AddClass(VersePath, "computes", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier, ScopeUnion});
	AddClass(VersePath, "concrete", EAccessLevel::Public, {ScopeClass, ScopeClassMacro, ScopeStruct, ScopeStructMacro, ScopeSpecifier});
	AddClass(VersePath, "constructor", EAccessLevel::Public, {ScopeFunction, ScopeName, ScopeIdentifier, ScopeSpecifier});
	AddClass(VersePath, "converges", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier, ScopeUnion});
	AddClass(VersePath, "customattribhandler", EAccessLevel::EpicInternal, {ScopeAttributeClass, ScopeAttribute});
	AddClass(VersePath, "decides", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	FBuiltInDefinition& Deprecated = AddClass(VersePath, "deprecated", EAccessLevel::EpicInternal, {ScopeClass, ScopeStruct, ScopeData, ScopeFunction, ScopeEnum, ScopeEnumerator, ScopeInterface, ScopeAttribute, ScopeTypeDefinition, ScopeModule});
	AddMember(Deprecated, "Message", StringType);
	AddMember(Deprecated, "DiscontinuedAtFNVersion", IntType);
	AddClass(VersePath, "experimental", EAccessLevel::EpicInternal, {ScopeClass, ScopeStruct, ScopeData, ScopeFunction, ScopeEnum, ScopeEnumerator, ScopeInterface, ScopeTypeDefinition, ScopeAttribute, ScopeModule});
	AddClass(VersePath, "expose_to_web_data_sync_service_reads", EAccessLevel::EpicInternal, {ScopeData, ScopeAttribute});
	AddClass(VersePath, "expose_to_web_data_sync_service_writes", EAccessLevel::EpicInternal, {ScopeData, ScopeAttribute});
	AddClass(VersePath, "final", EAccessLevel::Public, {ScopeFunction, ScopeData, ScopeClass, ScopeClassMacro, ScopeName, ScopeSpecifier, ScopeUnion});
	AddClass(VersePath, "final_super", EAccessLevel::Public, {ScopeClass, ScopeClassMacro});
	AddClass(VersePath, "final_super_base", EAccessLevel::EpicInternal, {ScopeClass, ScopeClassMacro, ScopeInterface, ScopeInterfaceMacro});
	AddClass(VersePath, "getter_attribute", EAccessLevel::EpicInternal, {ScopeData, ScopeName, ScopeSpecifier});
	AddClass(VersePath, "ignore_unreachable", EAccessLevel::EpicInternal, {ScopeExpression, ScopeAttribute});
	AddClass(VersePath, "intrinsic", EAccessLevel::Private, {ScopeFunction, ScopeSpecifier});
	AddClass(VersePath, "localizes", EAccessLevel::Public, {ScopeName, ScopeData, ScopeSpecifier, ScopeFunction});
	AddClass(VersePath, "module_scoped_var_weak_map_key", EAccessLevel::EpicInternal, {ScopeClass, ScopeClassMacro, ScopeSpecifier});
	AddClass(VersePath, "native", EAccessLevel::EpicInternal, {ScopeClass, ScopeStruct, ScopeFunction, ScopeData, ScopeEnum, ScopeEnumerator, ScopeAttributeClass, ScopeInterface, ScopeName, ScopeTypeDefinition, ScopeSpecifier});
	AddClass(VersePath, "native_callable", EAccessLevel::EpicInternal, {ScopeFunction, ScopeName, ScopeSpecifier});
	AddClass(VersePath, "open", EAccessLevel::Public, {ScopeEnum, ScopeEnumMacro, ScopeUnion});
	AddClass(VersePath, "override", EAccessLevel::Public, {ScopeFunction, ScopeData, ScopeName, ScopeSpecifier});
	AddClass(VersePath, "persistable", EAccessLevel::Public, {ScopeClass, ScopeClassMacro, ScopeStruct, ScopeStructMacro, ScopeEnum, ScopeEnumMacro, ScopeSpecifier, ScopeUnion});
	AddClass(VersePath, "persistent", EAccessLevel::EpicInternal, {ScopeClass, ScopeClassMacro, ScopeStruct, ScopeStructMacro, ScopeSpecifier});
	AddClass(VersePath, "predicts", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier, ScopeData, ScopeName, ScopeSpecifier});
	AddClass(VersePath, "predicts_compatible", EAccessLevel::EpicInternal, {ScopeClass});
	AddClass(VersePath, "predicts_extern", EAccessLevel::EpicInternal, {ScopeData});
	AddClass(VersePath, "reads", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	AddClass(VersePath, "rtfm_always_open", EAccessLevel::EpicInternal, {ScopeFunction});
	AddClass(VersePath, "setter_attribute", EAccessLevel::EpicInternal, {ScopeData, ScopeName, ScopeSpecifier});
	AddClass(VersePath, "suspends", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	AddClass(VersePath, "transacts", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	AddClass(VersePath, "uht_comparable", EAccessLevel::EpicInternal, {ScopeStruct, ScopeStructMacro});
	AddClass(VersePath, "unique", EAccessLevel::Public, {ScopeClass, ScopeClassMacro, ScopeInterface, ScopeInterfaceMacro, ScopeSpecifier});
	AddClass(VersePath, "varies", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	AddClass(VersePath, "vm_no_effect_token", EAccessLevel::EpicInternal, {ScopeFunction});
	AddClass(VersePath, "writes", EAccessLevel::Public, {ScopeFunction, ScopeClass, ScopeInterface, ScopeStruct, ScopeAttributeClass, ScopeEffect, ScopeSpecifier});
	FBuiltInDefinition& Available = AddClass(NativePath, "available", EAccessLevel::EpicInternal, {ScopeClass, ScopeStruct, ScopeData, ScopeFunction, ScopeEnum, ScopeEnumerator, ScopeInterface, ScopeAttribute, ScopeTypeDefinition, ScopeSuperType, ScopeModule});
	AddMember(Available, "MinUploadedAtFNVersion", IntType);

	// What follows is a copy of the names of PopulateCoreAPI, which `semacompare` checks: by name, kind and count only.

	// As _InfDefinition and _NaNDefinition: the type is the float type of the one value
	const TQueryHandle<FBuiltInDefinition> IntrinsicClass = GetHandle(VersePath, "intrinsic");
	const auto AddFloat = [&Context, &Add, &VersePath, &IntrinsicClass](const char* Name, double Value)
	{
		FBuiltInDefinition& Definition = Add(VersePath, Name, EDefinitionKind::Data);
		Definition.Type = Context.Execute(FloatTypeQuery, Value, Value);
		Definition.Attributes.Add(IntrinsicClass);
	};
	AddFloat("Inf", std::numeric_limits<double>::infinity());
	AddFloat("NaN", std::numeric_limits<double>::quiet_NaN());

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

		const TOutputHandle<FBuiltInDefinition> Handle = GetHandle(Definition.ModulePath, Definition.Name);
		Handle.Finalize(MoveTemp(Definition));
		Entry.Definition = Handle;
	}
	checkf(MadeHandles.Num() == Table.Entries.Num(), TEXT("The built-in table made a handle for a definition it does not have"));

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
