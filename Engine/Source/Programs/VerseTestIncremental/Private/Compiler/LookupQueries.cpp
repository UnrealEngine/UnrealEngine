// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/LookupQueries.h"

#include "Compiler/BuiltInQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Templates/UnrealTemplate.h"

#include <cstring>

// 1 - initial version
static constexpr uint32 GLookupNameQueryVersion = 1;

// As CSemanticProgram::PopulateCoreAPI of the legacy compiler, which has the program use the Verse module
static FRootUsing MakeRootUsing()
{
	FRootUsing RootUsing;
	RootUsing.ModulePaths.Add(MakeBuiltInModule().Path);
	return RootUsing;
}

static void RegisterLookupQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&LookupNameQuery, "LookupNameQuery")
		.SetVersion(GLookupNameQueryVersion)
		.AddData(MakeRootUsing());
}
static const FQueryRegistrar GLookupQueriesRegistrar(&RegisterLookupQueries);

// The path of the module that Path is a submodule of, empty if it is not one
static uLang::CUTF8String GetParentPath(const uLang::CUTF8String& Path)
{
	const char* Begin = Path.AsCString();
	const char* LastSlash = std::strrchr(Begin, '/');
	if (LastSlash == nullptr || LastSlash == Begin)
	{
		return uLang::CUTF8String();
	}
	return uLang::CUTF8String("%.*s", static_cast<int>(LastSlash - Begin), Begin);
}

static bool HasAnything(const FModuleMember& Member)
{
	return Member.Declarations.Num() > 0 || Member.bSubmodule || !Member.BuiltIn.Identity.IsZero();
}

void LookupNameQuery(IQueryContext& Context, TOutputHandle<FNameLookup> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, uLang::CUTF8String Name)
{
	// The scope, then each module it is in, then the modules the root uses. A module is searched once.
	TArray<uLang::CUTF8String> Paths;
	for (uLang::CUTF8String Path = Scope.Get()->Path; Path.IsFilled(); Path = GetParentPath(Path))
	{
		Paths.Add(Path);
	}
	for (const uLang::CUTF8String& Path : Context.GetQueryData<FRootUsing>()->ModulePaths)
	{
		Paths.AddUnique(Path);
	}

	FNameLookup Result;
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		const TQueryHandle<FModuleParts> Module = Index == 0 ? Scope : Context.Execute(ModulePartsQuery, Project, Paths[Index]);
		const TQueryHandle<FModuleMember> Member = Context.Execute(ModuleMemberQuery, Module, Name);
		if (HasAnything(*Member.Get()))
		{
			Result.Candidates.Add(Member);
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}
