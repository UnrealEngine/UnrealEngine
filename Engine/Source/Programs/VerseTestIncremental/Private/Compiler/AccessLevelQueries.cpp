// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/AccessLevelQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/Legacy/Parser/ReservedSymbols.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ModuleQueries.h"
#include "Compiler/ProjectQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/SourceProject/UploadedAtFNVersion.h"

// 1 - initial version
// 2 - `scoped{..}` with module paths
static constexpr uint32 GDefinitionAccessLevelQueryVersion = 2;

struct FAccessLevelWords
{
	/** The name of the scoped macro */
	uLang::CUTF8String ScopedMacro;
};
NESS_REFLECT_STRUCT(, FAccessLevelWords, void, ScopedMacro);

// From the reserved symbols of the legacy compiler
static FAccessLevelWords MakeAccessLevelWords()
{
	FAccessLevelWords Words;
	Words.ScopedMacro = uLang::CUTF8String(VerseLegacy::GetReservedSymbol(VerseLegacy::EReservedSymbol::Scoped));

	return Words;
}

static void RegisterAccessLevelQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DefinitionAccessLevelQuery, "DefinitionAccessLevelQuery")
		.SetVersion(GDefinitionAccessLevelQueryVersion)
		.AddData(MakeAccessLevelWords());
}
static const FQueryRegistrar GAccessLevelQueriesRegistrar(&RegisterAccessLevelQueries);

// A built-in access level by name. False if not handled.
static bool GetNamedLevel(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprIdentifierUnresolved& Identifier, TArray<EAccessLevel>& OutLevels)
{
	if (Identifier.Context() || Identifier.Qualifier())
	{
		// TODO: a qualified attribute (AnalyzeQualifier)
		return false;
	}

	const TQueryHandle<FResolvedIdentifier> ResolvedHandle = Context.Execute(ResolveIdentifierQuery, Project, Scope, uLang::CUTF8String(Identifier._Symbol.GetText()));
	const FResolvedIdentifier& Resolved = *ResolvedHandle.Get();
	if (Resolved.Kind != EResolvedKind::BuiltIn)
	{
		// TODO: an attribute class of a source file, which a `scoped` definition is too, and the errors for a name that is no attribute
		return false;
	}
	const FBuiltInDefinition& BuiltIn = *Resolved.BuiltIn.Get();
	if (BuiltIn.Kind != EBuiltInKind::AccessLevel)
	{
		return false;
	}
	OutLevels.Add(BuiltIn.AccessLevel);

	return true;
}

// As AnalyzeMacroCall_Scoped and ResolveScopedModulePaths of the legacy compiler, for module paths. False if not handled.
static bool GetScopedLevel(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const VerseInc::CExprMacroCall& MacroCall, TArray<EAccessLevel>& OutLevels, TArray<TQueryHandle<FModuleParts>>& OutScopes)
{
	if (!VerseInc::IsPlainIdentifier(*MacroCall.Name(), Context.GetQueryData<FAccessLevelWords>()->ScopedMacro))
	{
		// TODO: any other macro as an attribute (AnalyzeAttributes)
		return false;
	}

	// One untagged clause with a module in it, as ValidateMacroForm
	const uLang::TArray<VerseInc::CExprMacroCall::CClause>& Clauses = MacroCall.Clauses();
	if (Clauses.Num() != 1 || Clauses[0].Tag() != VerseInc::EMacroClauseTag::None || Clauses[0].Exprs().Num() == 0)
	{
		// TODO: ErrSemantic_NotEnoughMacroClauses, ErrSemantic_TooManyMacroClauses, ErrSyntax_UnexpectedClauseTag and ErrSemantic_MalformedMacro
		return false;
	}

	for (const uLang::TSRef<VerseInc::CExpressionBase>& ModuleReference : Clauses[0].Exprs())
	{
		if (ModuleReference->GetNodeType() != VerseInc::EAstNodeType::Literal_Path)
		{
			// TODO: a module by name, and ErrSemantic_ExpectedModule for anything else
			return false;
		}

		const TQueryHandle<FModuleParts> Module = Context.Execute(ModulePartsQuery, Project, static_cast<const VerseInc::CExprPath&>(*ModuleReference)._Path);
		if (Module.Get()->Parts.Num() == 0)
		{
			// TODO: a path that is no module here, which Legacy keeps as unresolved, or a module of a `module{}` definition (TryResolvePathToModule)
			return false;
		}

		// Each module once
		if (!OutScopes.ContainsByPredicate([&Module](const TQueryHandle<FModuleParts>& Listed) { return Listed.Identity == Module.Identity; }))
		{
			OutScopes.Add(Module);
		}
	}
	OutLevels.Add(EAccessLevel::Scoped);

	return true;
}

// Adds the levels the attributes say to OutLevels, and the modules of a scoped level to OutScopes. False if an attribute is not handled.
PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
static bool GetStatedLevels(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExpressionBase& Attributed, TArray<EAccessLevel>& OutLevels, TArray<TQueryHandle<FModuleParts>>& OutScopes)
{
	for (const VerseInc::SAttribute& Attribute : Attributed._Attributes)
	{
		if (Attribute._Type != VerseInc::SAttribute::EType::Specifier)
		{
			// TODO: an `@attribute` (AnalyzeAttributes)
			return false;
		}

		bool bHandled = false;
		switch (Attribute._Expression->GetNodeType())
		{
		case VerseInc::EAstNodeType::Identifier_Unresolved:
			bHandled = GetNamedLevel(Context, Project, Scope, static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Attribute._Expression), OutLevels);
			break;
		case VerseInc::EAstNodeType::MacroCall:
			bHandled = GetScopedLevel(Context, Project, static_cast<const VerseInc::CExprMacroCall&>(*Attribute._Expression), OutLevels, OutScopes);
			break;
		default:
			// TODO: any other attribute that is not a name or a macro (AnalyzeAttributes)
			break;
		}
		if (!bHandled)
		{
			return false;
		}
	}

	return true;
}
PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS

// As CModule::GetDefaultDefinitionAccessLevel of the legacy compiler. False if the default is not handled.
static bool GetModuleDefaultLevel(const FModuleParts& Module, EAccessLevel& OutLevel)
{
	for (const FModulePart& Part : Module.Parts)
	{
		const FDesugaredPackage& Package = *Part.Package.Get();
		if (!Package.Settings.Get()->Settings._bTreatModulesAsImplicit
			|| !VerseLegacy::VerseFN::UploadedAtFNVersion::AssetModulesDefaultToProjectScope(Package.UploadedAtFNVersion))
		{
			OutLevel = EAccessLevel::Internal;
			return true;
		}
	}

	// TODO: a module whose parts are all of packages with implicit modules: scoped to the packages' root modules, or epic_internal
	return false;
}

// As the access level part of the attributes task of AnalyzeDataDefinition, GetAccessLevelFromAttributes and CDefinition::DerivedAccessLevel of the legacy compiler
static FDefinitionAccessLevel AnalyzeAccessLevel(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const FDeclaration& Declaration)
{
	FDefinitionAccessLevel Result;

	if (Declaration.Kind != EDeclarationKind::Data)
	{
		// TODO: every other kind of definition. Most separate their access attributes from the others first (SeparateAccessAttributes).
		return Result;
	}

	const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
	check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
	const VerseInc::CExprDefinition& DefinitionNode = static_cast<const VerseInc::CExprDefinition&>(*Node);

	// The identifier the definition names, as DeclarationQuery finds it
	const VerseInc::CExpressionBase* Element = DefinitionNode.Element().Get();
	if (Element->GetNodeType() == VerseInc::EAstNodeType::Definition_Var)
	{
		// TODO: the attributes of `var` say who can write it (CDataDefinition::SetVarAccessLevel)
		Element = static_cast<const VerseInc::CExprVar&>(*Element).Operand().Get();
	}
	else if (Element->GetNodeType() == VerseInc::EAstNodeType::Definition_Live)
	{
		Element = static_cast<const VerseInc::CExprLive&>(*Element).Operand().Get();
	}
	check(Element->GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved);
	if (static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Element).Context().IsValid())
	{
		// An extension field is an error and no data member (AnalyzeDataDefinition, LSA:21296-21304)
		return Result;
	}

	// The name's attributes, then the definition's (AnalyzeNameAndDefAttributes)
	TArray<EAccessLevel> Levels;
	TArray<TQueryHandle<FModuleParts>> Scopes;
	if (!GetStatedLevels(Context, Project, Declaration.Parent, *Element, Levels, Scopes)
		|| !GetStatedLevels(Context, Project, Declaration.Parent, DefinitionNode, Levels, Scopes))
	{
		return Result;
	}

	if (Levels.Num() > 1)
	{
		// TODO: ErrSemantic_AccessLevelConflict and ErrSemantic_DuplicateAccessLevel
		return Result;
	}

	if (Levels.Num() == 1)
	{
		const EAccessLevel Level = Levels[0];
		if (Level == EAccessLevel::Private || Level == EAccessLevel::Protected)
		{
			// TODO: ErrSemantic_InvalidAccessLevel outside a class, and then public
			return Result;
		}
		if (Level == EAccessLevel::Scoped && Scopes.Num() == 0)
		{
			// TODO: `scoped` with no modules (GetScopedModulesFromAttribute)
			return Result;
		}

		// TODO: fields of transform_component that are made public (SOL-820 in AnalyzeDataDefinition)
		Result.Kind = EDefinitionAccessLevelKind::HasLevel;
		Result.Level = Level;
		Result.bStated = true;
		Result.Scopes = MoveTemp(Scopes);
		return Result;
	}

	// TODO: the level of the definition it overrides (GetDefinitionAccessibilityRoot), for a member of a class
	if (GetModuleDefaultLevel(*Declaration.Parent.Get(), Result.Level))
	{
		Result.Kind = EDefinitionAccessLevelKind::HasLevel;
	}
	return Result;
}

void DefinitionAccessLevelQuery(IQueryContext& Context, TOutputHandle<FDefinitionAccessLevel> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition)
{
	OutHandle.Finalize(AnalyzeAccessLevel(Context, Project, *Definition.Get()));
}
