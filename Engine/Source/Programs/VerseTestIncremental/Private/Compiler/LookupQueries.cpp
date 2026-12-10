// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/LookupQueries.h"

#include "Compiler/BuiltInQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Templates/UnrealTemplate.h"

#include <cstring>

// 1 - initial version
// 2 - the module path of each candidate
static constexpr uint32 GLookupNameQueryVersion = 2;

// 1 - initial version
static constexpr uint32 GResolveIdentifierQueryVersion = 1;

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
		.AddVersion(GLookupNameQueryVersion)
		.AddData(MakeRootUsing());

	Session.RegisterQuery(&ResolveIdentifierQuery, "ResolveIdentifierQuery")
		.AddVersion(GResolveIdentifierQueryVersion);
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
	return Member.Declarations.Num() > 0 || Member.bSubmodule || !Member.BuiltIn.IsNullOrEmpty();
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
			Result.Candidates.Add(FNameCandidate{Member, Paths[Index]});
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}

const char* ToString(EResolvedKind Kind)
{
	switch (Kind)
	{
	case EResolvedKind::Nothing: return "nothing";
	case EResolvedKind::MoreThanOne: return "more than one";
	case EResolvedKind::Declaration: return "declaration";
	case EResolvedKind::BuiltIn: return "built-in";
	case EResolvedKind::Submodule: return "submodule";
	}
	return "";
}

void ResolveIdentifierQuery(IQueryContext& Context, TOutputHandle<FResolvedIdentifier> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, uLang::CUTF8String Name)
{
	const FNameLookup& Lookup = *Context.Execute(LookupNameQuery, Project, Scope, Name).Get();

	// TODO: `Self`, `super`, `local`, the innate macros and the reserved operators, before any lookup (AnalyzeIdentifier)
	// TODO: drop what the using package cannot see; the package is not an argument yet (FilterByPackageVisibility, CAstPackage::CanSeeDefinition)

	FResolvedIdentifier Result;
	int32 NumDefinitions = 0;
	for (const FNameCandidate& Candidate : Lookup.Candidates)
	{
		const FModuleMember& Member = *Candidate.Member.Get();
		for (const TQueryHandle<FDeclaration>& Declaration : Member.Declarations)
		{
			++NumDefinitions;
			Result.Kind = EResolvedKind::Declaration;
			Result.Declaration = Declaration;
		}
		if (!Member.BuiltIn.IsNullOrEmpty())
		{
			++NumDefinitions;
			Result.Kind = EResolvedKind::BuiltIn;
			Result.BuiltIn = Member.BuiltIn;
		}
		if (Member.bSubmodule)
		{
			++NumDefinitions;
			Result.Kind = EResolvedKind::Submodule;
			const uLang::CUTF8String Path("%s/%s", Candidate.ModulePath.AsCString(), Name.AsCString());
			Result.Submodule = Context.Execute(ModulePartsQuery, Project, Path);
		}
	}

	if (NumDefinitions > 1)
	{
		// TODO: choose among them (IsAccessibleFrom, RemoveAliasesOfSameType, overload sets and ErrSemantic_AmbiguousIdentifier in ResolveIdentifierToDefinitions)
		Result = FResolvedIdentifier();
		Result.Kind = EResolvedKind::MoreThanOne;
	}

	// TODO: for Nothing, the "Unknown identifier" glitch and its `using` hint (CreateGlitchForMissingUsing)

	OutHandle.Finalize(MoveTemp(Result));
}
