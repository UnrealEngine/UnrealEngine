// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/AccessLevelQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ModuleQueries.h"
#include "Compiler/ProjectQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/SourceProject/UploadedAtFNVersion.h"

// 1 - initial version
static constexpr uint32 GDefinitionAccessLevelQueryVersion = 1;

static void RegisterAccessLevelQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DefinitionAccessLevelQuery, "DefinitionAccessLevelQuery")
		.SetVersion(GDefinitionAccessLevelQueryVersion);
}
static const FQueryRegistrar GAccessLevelQueriesRegistrar(&RegisterAccessLevelQueries);

// Adds the levels the attributes say to OutLevels. False if an attribute is not handled.
static bool GetStatedLevels(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExpressionBase& Attributed, TArray<EAccessLevel>& OutLevels)
{
	for (const VerseInc::SAttribute& Attribute : Attributed._Attributes)
	{
		if (Attribute._Type != VerseInc::SAttribute::EType::Specifier)
		{
			// TODO: an `@attribute` (AnalyzeAttributes)
			return false;
		}
		if (Attribute._Expression->GetNodeType() != VerseInc::EAstNodeType::Identifier_Unresolved)
		{
			// TODO: `scoped{..}` and any other attribute that is not a name (AnalyzeAttributes, GetScopedModulesFromAttribute)
			return false;
		}
		const VerseInc::CExprIdentifierUnresolved& Identifier = static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Attribute._Expression);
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
	}
	return true;
}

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
	if (!GetStatedLevels(Context, Project, Declaration.Parent, *Element, Levels)
		|| !GetStatedLevels(Context, Project, Declaration.Parent, DefinitionNode, Levels))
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
		if (Level == EAccessLevel::Scoped)
		{
			// TODO: the modules of a scoped level (GetScopedModulesFromAttribute)
			return Result;
		}

		// TODO: fields of transform_component that are made public (SOL-820 in AnalyzeDataDefinition)
		Result.Kind = EDefinitionAccessLevelKind::HasLevel;
		Result.Level = Level;
		Result.bStated = true;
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
