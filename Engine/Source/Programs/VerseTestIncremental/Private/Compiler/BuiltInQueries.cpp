// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/BuiltInQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// 1 - initial version
// 2 - an entry of a type alias has the type it names
// 3 - an entry of an access level has the level it sets
static constexpr uint32 GBuiltInTableQueryVersion = 3;

// 1 - initial version
// 2 - outputs the handle of the type a type alias names
// 3 - outputs the level an access level sets
static constexpr uint32 GBuiltInDefinitionQueryVersion = 3;

FBuiltInModule MakeBuiltInModule()
{
	return FBuiltInModule{"/Verse.org/Verse"};
}

// As CSemanticProgram::PopulateCoreAPI of the legacy compiler: the global type aliases and the access level attribute classes
static FBuiltInTable MakeBuiltInTable()
{
	const uLang::CUTF8String ModulePath = MakeBuiltInModule().Path;

	FBuiltInTable Table;

	const auto AddTypeAlias = [&Table, &ModulePath](const char* Name, const FType* Type)
	{
		FBuiltInTableEntry& Entry = Table.Definitions.AddDefaulted_GetRef();
		Entry.ModulePath = ModulePath;
		Entry.Name = Name;
		Entry.Kind = EBuiltInKind::TypeAlias;
		if (Type != nullptr)
		{
			Entry.bHasAliasType = true;
			Entry.AliasType = *Type;
		}
	};
	const auto AddKindAlias = [&AddTypeAlias](const char* Name, ETypeKind Kind)
	{
		FType Type;
		Type.Kind = Kind;
		AddTypeAlias(Name, &Type);
	};

	AddKindAlias("false", ETypeKind::False);
	AddKindAlias("true", ETypeKind::True);
	AddKindAlias("void", ETypeKind::Void);
	AddKindAlias("any", ETypeKind::Any);
	AddKindAlias("comparable", ETypeKind::Comparable);
	AddKindAlias("logic", ETypeKind::Logic);
	AddKindAlias("rational", ETypeKind::Rational);
	AddKindAlias("char", ETypeKind::Char8);
	AddKindAlias("char32", ETypeKind::Char32);

	const FType IntType = MakeIntType();
	AddTypeAlias("int", &IntType);
	const FType FloatType = MakeFloatType();
	AddTypeAlias("float", &FloatType);

	// TODO: `string` is the array of `char`, and `type` is the type of types from `false` to `any` (_stringAlias, _typeAlias in PopulateCoreAPI)
	AddTypeAlias("string", nullptr);
	AddTypeAlias("type", nullptr);

	const auto AddAccessLevel = [&Table, &ModulePath](const char* Name, EAccessLevel Level)
	{
		FBuiltInTableEntry& Entry = Table.Definitions.AddDefaulted_GetRef();
		Entry.ModulePath = ModulePath;
		Entry.Name = Name;
		Entry.Kind = EBuiltInKind::AccessLevel;
		Entry.AccessLevel = Level;
	};
	AddAccessLevel("public", EAccessLevel::Public);
	AddAccessLevel("private", EAccessLevel::Private);
	AddAccessLevel("protected", EAccessLevel::Protected);
	AddAccessLevel("internal", EAccessLevel::Internal);
	AddAccessLevel("scoped", EAccessLevel::Scoped);
	AddAccessLevel("epic_internal", EAccessLevel::EpicInternal);

	Table.Definitions.Sort([](const FBuiltInTableEntry& A, const FBuiltInTableEntry& B) { return A.Name < B.Name; });
	return Table;
}

static void RegisterBuiltInQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&BuiltInTableQuery, "BuiltInTableQuery")
		.SetVersion(GBuiltInTableQueryVersion)
		.AddData(MakeBuiltInTable());

	Session.RegisterQuery(&BuiltInDefinitionQuery, "BuiltInDefinitionQuery")
		.SetVersion(GBuiltInDefinitionQueryVersion);
}
static const FQueryRegistrar GBuiltInQueriesRegistrar(&RegisterBuiltInQueries);

const char* ToString(EBuiltInKind Kind)
{
	switch (Kind)
	{
	case EBuiltInKind::TypeAlias: return "type alias";
	case EBuiltInKind::AccessLevel: return "access level";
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

void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle)
{
	FBuiltInTable Table = *Context.GetQueryData<FBuiltInTable>();
	OutHandle.Finalize(MoveTemp(Table));
}

void BuiltInDefinitionQuery(IQueryContext& Context, TOutputHandle<FBuiltInDefinition> OutHandle, uLang::CUTF8String Name)
{
	const FBuiltInTable* Table = Context.Execute(BuiltInTableQuery).Get();

	const FBuiltInTableEntry* Found = Table->Definitions.FindByPredicate([&Name](const FBuiltInTableEntry& Entry) { return Entry.Name == Name; });
	check(Found != nullptr);

	FBuiltInDefinition Definition;
	Definition.ModulePath = Found->ModulePath;
	Definition.Name = Found->Name;
	Definition.Kind = Found->Kind;
	Definition.AccessLevel = Found->AccessLevel;
	if (Found->bHasAliasType)
	{
		Definition.AliasType = InternType(Context, Found->AliasType);
	}
	OutHandle.Finalize(MoveTemp(Definition));
}

uLang::CUTF8String GetQualifiedName(const FBuiltInDefinition& Definition)
{
	return uLang::CUTF8String("(%s:)%s", Definition.ModulePath.AsCString(), Definition.Name.AsCString());
}
