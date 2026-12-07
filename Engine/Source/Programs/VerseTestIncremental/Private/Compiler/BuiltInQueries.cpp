// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/BuiltInQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include <limits>

// 1 - initial version
// 2 - an entry of a type alias has the type it names
// 3 - an entry of an access level has the level it sets
// 4 - `string` and `type` have their type, its parts as values
// 5 - makes the table itself, each type alias with the handle of its type
static constexpr uint32 GBuiltInTableQueryVersion = 5;

// 1 - initial version
// 2 - outputs the handle of the type a type alias names
// 3 - outputs the level an access level sets
// 4 - interns the parts of a type alias's type
// 5 - outputs its entry of the table as it is
static constexpr uint32 GBuiltInDefinitionQueryVersion = 5;

FBuiltInModule MakeBuiltInModule()
{
	return FBuiltInModule{"/Verse.org/Verse"};
}

static void RegisterBuiltInQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&BuiltInTableQuery, "BuiltInTableQuery")
		.AddVersion(GBuiltInTableQueryVersion)
		.AddData(MakeBuiltInModule());

	Session.RegisterQuery(&BuiltInDefinitionQuery, "BuiltInDefinitionQuery")
		.AddVersion(GBuiltInDefinitionQueryVersion);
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

// The global type aliases and the access level attribute classes
void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle)
{
	const uLang::CUTF8String ModulePath = Context.GetQueryData<FBuiltInModule>()->Path;

	FBuiltInTable Table;

	const auto OfKind = [&Context](ETypeKind Kind) -> TQueryHandle<FType>
	{
		return Context.Execute(GlobalTypeQuery, Kind);
	};
	const auto AddTypeAlias = [&Table, &ModulePath](const char* Name, const TQueryHandle<FType>& Type)
	{
		FBuiltInDefinition& Definition = Table.Definitions.AddDefaulted_GetRef();
		Definition.ModulePath = ModulePath;
		Definition.Name = Name;
		Definition.Kind = EBuiltInKind::TypeAlias;
		Definition.AliasType = Type;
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
	AddTypeAlias("int", Context.Execute(IntTypeQuery, FIntBound{}, FIntBound{}));

	// Negative infinity to NaN, as _floatType of the legacy compiler
	AddTypeAlias("float", Context.Execute(FloatTypeQuery, -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()));

	AddTypeAlias("string", Context.Execute(ArrayTypeQuery, OfKind(ETypeKind::Char8)));
	AddTypeAlias("type", Context.Execute(TypeTypeQuery, OfKind(ETypeKind::False), OfKind(ETypeKind::Any)));

	const auto AddAccessLevel = [&Table, &ModulePath](const char* Name, EAccessLevel Level)
	{
		FBuiltInDefinition& Definition = Table.Definitions.AddDefaulted_GetRef();
		Definition.ModulePath = ModulePath;
		Definition.Name = Name;
		Definition.Kind = EBuiltInKind::AccessLevel;
		Definition.AccessLevel = Level;
	};
	AddAccessLevel("public", EAccessLevel::Public);
	AddAccessLevel("private", EAccessLevel::Private);
	AddAccessLevel("protected", EAccessLevel::Protected);
	AddAccessLevel("internal", EAccessLevel::Internal);
	AddAccessLevel("scoped", EAccessLevel::Scoped);
	AddAccessLevel("epic_internal", EAccessLevel::EpicInternal);

	Table.Definitions.Sort([](const FBuiltInDefinition& A, const FBuiltInDefinition& B) { return A.Name < B.Name; });

	OutHandle.Finalize(MoveTemp(Table));
}

void BuiltInDefinitionQuery(IQueryContext& Context, TOutputHandle<FBuiltInDefinition> OutHandle, uLang::CUTF8String Name)
{
	const FBuiltInTable* Table = Context.Execute(BuiltInTableQuery).Get();

	const FBuiltInDefinition* Found = Table->Definitions.FindByPredicate([&Name](const FBuiltInDefinition& Definition) { return Definition.Name == Name; });
	check(Found != nullptr);

	FBuiltInDefinition Definition = *Found;
	OutHandle.Finalize(MoveTemp(Definition));
}

uLang::CUTF8String GetQualifiedName(const FBuiltInDefinition& Definition)
{
	return uLang::CUTF8String("(%s:)%s", Definition.ModulePath.AsCString(), Definition.Name.AsCString());
}
