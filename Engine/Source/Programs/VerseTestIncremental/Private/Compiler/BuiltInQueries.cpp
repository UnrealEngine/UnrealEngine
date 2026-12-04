// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/BuiltInQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// 1 - initial version
static constexpr uint32 GBuiltInTableQueryVersion = 1;

// 1 - initial version
static constexpr uint32 GBuiltInDefinitionQueryVersion = 1;

FBuiltInModule MakeBuiltInModule()
{
	return FBuiltInModule{"/Verse.org/Verse"};
}

// As CSemanticProgram::PopulateCoreAPI of the legacy compiler: the global type aliases and the access level attribute classes
static FBuiltInTable MakeBuiltInTable()
{
	const uLang::CUTF8String ModulePath = MakeBuiltInModule().Path;

	FBuiltInTable Table;
	for (const char* Name : {"false", "true", "void", "any", "comparable", "logic", "int", "float", "rational", "char", "char32", "string", "type"})
	{
		Table.Definitions.Add(FBuiltInDefinition{ModulePath, Name, EBuiltInKind::TypeAlias});
	}
	for (const char* Name : {"public", "private", "protected", "internal", "scoped", "epic_internal"})
	{
		Table.Definitions.Add(FBuiltInDefinition{ModulePath, Name, EBuiltInKind::AccessLevel});
	}

	Table.Definitions.Sort([](const FBuiltInDefinition& A, const FBuiltInDefinition& B) { return A.Name < B.Name; });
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

void BuiltInTableQuery(IQueryContext& Context, TOutputHandle<FBuiltInTable> OutHandle)
{
	FBuiltInTable Table = *Context.GetQueryData<FBuiltInTable>();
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
