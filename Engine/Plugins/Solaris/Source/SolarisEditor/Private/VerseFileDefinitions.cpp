// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFileDefinitions.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AutoRTFM.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisIde.h"
#include "ISolarisRuntime.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SolBuildResults.h"
#include "SolarisLoadCompilerModule.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Semantics/DataDefinition.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "uLang/Semantics/TypeAlias.h"
#include "uLang/Semantics/TypeVariable.h"
#include "uLang/SourceProject/PackageRole.h"
#include "uLang/SourceProject/SourceProject.h"
#include "uLang/SourceProject/VerseScope.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Syntax/VstPrint.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

#define LOCTEXT_NAMESPACE "VerseFileDefinitions"

/*
 * Forwarding definitions for moved Verse files.
 *
 * When the Verse Explorer moves a Verse file to another module, Verse code and content that refer to the file's
 * definitions by their old paths break. The explorer can instead leave a forwarding file at the old path, with a
 * definition for each moved one that forwards to it at its new path. This file provides what the explorer needs:
 *
 * - HasUsableBuild tells whether there's a build to gather them from.
 * - GetFileContents gathers the top-level definitions of the moved files and decides for each whether it can be
 *   forwarded, or only the names of their definitions, for files that get no forwarding file.
 * - GetFolderScopeVersePath gives the module of a file from its folders.
 * - IsBuildCurrentFor tells whether the build is current for the packages of paths, such as the one a file moves to.
 * - CanAccessModule tells whether the old module can still reach the module the file moves to, and IsAtLeastAsAccessible
 *   whether all code that can reach the old module can also reach the new one.
 * - GenerateForwardingFile writes the forwarding file.
 *
 * Where the definitions come from
 *
 * The definitions come from the editor's last successful Verse build, from its analysis of each file: the file's
 * module, its definitions with their kinds, access levels, resolved and qualified types, effects and persistence, its
 * `using` expressions with the modules they resolve to, and the type aliases elsewhere that name its types. The aliases
 * are searched for once for all files, since that walks every user scope of the program. Definitions a previous move
 * left behind are recognized by their values and aren't forwarded again.
 *
 * The analysis is only there for the packages the build compiled from source. Each build starts from a fresh semantic
 * program, and an incremental build skips the packages whose fingerprint didn't change: it builds them from their
 * digest, the package's interface written as Verse code. Then the build has neither the package's files nor what other
 * packages can't see, such as its internal modules, which a folder module is unless a legacy .vmodule file makes it
 * public. GetFileContents reports such files as needing a build of all packages, and IsBuildCurrentFor tells the same
 * for the package a file moves to, whose modules decide whether the old module can access the new one. A build of all
 * packages doesn't help for precompiled packages: those loaded precompiled or holding native bindings stay built from
 * their digest.
 *
 * Whether a package changed since the build, which IsBuildCurrentFor tells, is decided like the compiler decides
 * whether to compile it again: by comparing the package's fingerprint, a hash of its settings and of the paths and text
 * of its files, with the one the build computed. A change to any file of the package counts, also to its formatting,
 * and so does a Verse file added since, which the asset registry lists but the build doesn't know, so the fingerprint
 * can't cover it. Without fingerprints, which the build only computes with Verse.UseIncrementalBuildFingerprints, the
 * compiler takes compiled packages to be unchanged, and so does this. Its user-initiated builds then compile all
 * packages.
 *
 * The forwarding file
 *
 * GenerateForwardingFile writes forwarding definitions for the forwardable definitions only. The targets are reached
 * through an internal helper module named after the file, whose `using` brings the new module into view; at the top
 * level, that `using` would make each forwarding definition ambiguous with its target. The helper also imports the
 * scopes of its qualified types that the file's own usings don't bring into view. The helper defines one target per
 * forwarded definition, named <Name>_forwarding_target, with fully qualified types, and each forwarding definition,
 * declared as written and qualified with the old module, refers to its target: types and type aliases become aliases,
 * constants constants, and functions call through.
 */

namespace UE::Verse::Private
{
	/** Key functions for sets of Verse names and paths: Verse is case-sensitive, unlike the FString defaults. */
	struct FVerseNameSetFuncs : BaseKeyFuncs<FString, FString>
	{
		static const FString& GetSetKey(const FString& Element)
		{
			return Element;
		}
		static bool Matches(const FString& Left, const FString& Right)
		{
			return Left.Equals(Right, ESearchCase::CaseSensitive);
		}
		static uint32 GetKeyHash(const FString& Key)
		{
			return FCrc::StrCrc32(*Key);
		}
	};
	using FVerseNameSet = TSet<FString, FVerseNameSetFuncs>;

	/** Key functions for maps by Verse name or path, see FVerseNameSetFuncs. */
	template <typename ValueType>
	struct TVerseNameMapFuncs : BaseKeyFuncs<TPair<FString, ValueType>, FString>
	{
		static const FString& GetSetKey(const TPair<FString, ValueType>& Element)
		{
			return Element.Key;
		}
		static bool Matches(const FString& Left, const FString& Right)
		{
			return Left.Equals(Right, ESearchCase::CaseSensitive);
		}
		static uint32 GetKeyHash(const FString& Key)
		{
			return FCrc::StrCrc32(*Key);
		}
	};
	template <typename ValueType>
	using TVerseNameMap = TMap<FString, ValueType, FDefaultSetAllocator, TVerseNameMapFuncs<ValueType>>;

	/** Adds Name to Names unless it's there already. */
	static void AddUniqueVerseName(TArray<FString>& Names, const FString& Name)
	{
		if (!Names.ContainsByPredicate([&Name](const FString& Existing) { return Existing.Equals(Name, ESearchCase::CaseSensitive); }))
		{
			Names.Add(Name);
		}
	}

	// The uLang semantic and syntax trees are AutoRTFM-disabled; only public functions that are unreachable in the closed call these.
	AUTORTFM_DISABLE static FString ToFString(const uLang::CUTF8String& String)
	{
		return FULangConversionUtils::ULangStrToFString(String);
	}

	AUTORTFM_DISABLE static FString ToFString(const uLang::CUTF8StringView& String)
	{
		return FULangConversionUtils::ULangStrToFString(uLang::CUTF8String(String));
	}

	AUTORTFM_DISABLE static FString QualifiedTypeCode(const uLang::CTypeBase* Type)
	{
		return Type ? ToFString(Type->AsCode(uLang::ETypeSyntaxPrecedence::Min, uLang::ETypeStringFlag::Qualified)) : FString();
	}

	AUTORTFM_DISABLE static const uLang::CModule* FindModule(const uLang::CSemanticProgram& Program, const FString& VersePath)
	{
		const uLang::CUTF8String Path = FULangConversionUtils::FStringToULangStr(VersePath);
		return Program.FindDefinitionByVersePath<uLang::CModule>(Path.ToStringView());
	}

	/** The definition's left-hand side as authored, e.g. "Score<public>(P:int)<transacts>:int". */
	AUTORTFM_DISABLE static FString GetDeclaration(const ::Verse::Vst::Definition& VstDefinition)
	{
		const ::Verse::Vst::TNodeRef<::Verse::Vst::Node>& LeftOperand = VstDefinition.GetOperandLeft();
		FString Declaration = ToFString(::Verse::PrettyPrintVst(LeftOperand));
		Declaration.TrimStartAndEndInline();

		// PrettyPrintVst only prints the specifiers of nodes below the one it starts from. For a type, that node is
		// the defined identifier itself, so its specifiers, such as <public>, are appended here. Prefix attributes
		// are left out, like the comments a full print of the node would also bring along.
		::Verse::Vst::NodeArray PrefixAux;
		::Verse::Vst::NodeArray PostfixAux;
		::Verse::Vst::PopulatePrePostfixAux(LeftOperand, PrefixAux, PostfixAux);
		for (const ::Verse::Vst::TNodeRef<::Verse::Vst::Node>& Specifier : PostfixAux)
		{
			if (Specifier->IsA<::Verse::Vst::Clause>() && Specifier->GetChildCount() == 1)
			{
				FString SpecifierCode = ToFString(::Verse::PrettyPrintVst(Specifier->GetChildren()[0]));
				SpecifierCode.TrimStartAndEndInline();
				Declaration += TEXT("<") + SpecifierCode + TEXT(">");
			}
		}
		return Declaration;
	}

	AUTORTFM_DISABLE static void CollectIdentifiers(const ::Verse::Vst::Node& Node, FVerseNameSet& OutIdentifiers)
	{
		if (const ::Verse::Vst::Identifier* Identifier = Node.AsNullable<::Verse::Vst::Identifier>())
		{
			OutIdentifiers.Add(ToFString(Identifier->GetSourceText()));
		}
		for (const ::Verse::Vst::TNodeRef<::Verse::Vst::Node>& Child : Node.GetChildren())
		{
			CollectIdentifiers(*Child, OutIdentifiers);
		}
		if (Node.GetAux().IsValid())
		{
			CollectIdentifiers(*Node.GetAux(), OutIdentifiers);
		}
	}

	/**
	 * The using paths whose modules define a name the authored declaration refers to. The declaration is copied as
	 * authored, so its names have to resolve the way they did in the original file, whatever types they denote.
	 */
	AUTORTFM_DISABLE static TArray<FString> GetDeclarationUsingPaths(const uLang::CSemanticProgram& Program, const FVerseNameSet& Identifiers,
		TConstArrayView<FString> UsingPaths, const FVerseNameSet& LocalNames)
	{
		TArray<FString> DeclarationUsingPaths;
		for (const FString& UsingPath : UsingPaths)
		{
			const uLang::CModule* Module = FindModule(Program, UsingPath);
			if (!Module)
			{
				continue;
			}
			for (const FString& Identifier : Identifiers)
			{
				if (LocalNames.Contains(Identifier))
				{
					continue;
				}
				const uLang::TOptional<uLang::CSymbol> Symbol = Program.GetSymbols()->Find(FULangConversionUtils::FStringToULangStr(Identifier).ToStringView());
				// CModule's override hides CLogicalScope's convenience overload, which still calls the override.
				if (Symbol.IsSet() && static_cast<const uLang::CLogicalScope&>(*Module).FindDefinitions(Symbol.GetValue()).Num() > 0)
				{
					DeclarationUsingPaths.Add(UsingPath);
					break;
				}
			}
		}
		return DeclarationUsingPaths;
	}

	AUTORTFM_DISABLE static void FillFunction(const uLang::CFunction& Function, FVerseFileDefinition& OutDefinition)
	{
		OutDefinition.Kind = EVerseFileDefinitionKind::Function;

		const uLang::SSignature& Signature = Function._Signature;
		const uLang::CTypeBase* ReturnType = Signature.GetReturnType();
		if (ReturnType && ReturnType->GetNormalType().AsNullable<uLang::CTypeType>())
		{
			OutDefinition.Kind = EVerseFileDefinitionKind::Other;
			OutDefinition.Reason = LOCTEXT("ParametricTypeNotForwardable", "is a parametric type.");
			return;
		}
		if (Function._ExtensionFieldAccessorKind != uLang::EExtensionFieldAccessorKind::Function)
		{
			OutDefinition.Reason = LOCTEXT("ExtensionNotForwardable", "is an extension method.");
			return;
		}
		// A constructor's body has to construct its result, which a call to the moved constructor doesn't.
		if (Function.IsConstructor())
		{
			OutDefinition.Reason = LOCTEXT("ConstructorNotForwardable", "is a constructor.");
			return;
		}
		const auto TypeVariables = Function.GetDefinitionsOfKind<uLang::CTypeVariable>();
		if (TypeVariables.begin() != TypeVariables.end())
		{
			OutDefinition.Reason = LOCTEXT("TypeParametersNotForwardable", "has type parameters.");
			return;
		}

		for (const uLang::CDataDefinition* Param : Signature.GetParams())
		{
			if (!Param || Param->GetName().IsNull() || Param->GetName().IsGenerated() || !Param->GetType())
			{
				OutDefinition.Reason = LOCTEXT("UnnamedParameterNotForwardable", "has unnamed or destructured parameters.");
				OutDefinition.Parameters.Reset();
				return;
			}
			OutDefinition.Parameters.Add({ ToFString(Param->AsNameStringView()), QualifiedTypeCode(Param->GetType()), Param->_bNamed });
		}

		uLang::CUTF8StringBuilder EffectBuilder;
		if (const uLang::CFunctionType* FunctionType = Signature.GetFunctionType())
		{
			FunctionType->BuildEffectAttributeCode(EffectBuilder);
		}
		OutDefinition.EffectSpecifiers = ToFString(EffectBuilder.ToStringView());
		OutDefinition.QualifiedType = QualifiedTypeCode(ReturnType);
		OutDefinition.bDecides = Signature.GetEffects()[uLang::EEffect::decides];
		OutDefinition.bForwardable = true;
	}

	AUTORTFM_DISABLE static void FillDataDefinition(const uLang::CDataDefinition& DataDefinition, FVerseFileDefinition& OutDefinition)
	{
		if (DataDefinition.IsVar())
		{
			if (DataDefinition.IsModuleScopedVar() && DataDefinition.IsPersistenceCompatConstraint())
			{
				OutDefinition.Reason = LOCTEXT("PersistableVarNotForwardable", "holds persisted player data.");
			}
			else
			{
				OutDefinition.Reason = LOCTEXT("VarNotForwardable", "is a module-scoped variable.");
			}
			return;
		}

		OutDefinition.Kind = EVerseFileDefinitionKind::Constant;
		OutDefinition.QualifiedType = QualifiedTypeCode(DataDefinition.GetType());
		if (OutDefinition.QualifiedType.IsEmpty())
		{
			OutDefinition.Reason = LOCTEXT("UnwritableTypeNotForwardable", "has a type that can't be written in Verse code.");
			return;
		}
		OutDefinition.bForwardable = true;
	}

	/**
	 * Returns false for definitions that aren't declared by the file, such as generated ones. VstDefinition is the
	 * definition's syntax tree, as the build compiled it, if known.
	 */
	AUTORTFM_DISABLE static bool FillDefinition(const uLang::CSemanticProgram& Program, const uLang::CDefinition& Definition, const ::Verse::Vst::Definition* VstDefinition,
		TConstArrayView<FString> UsingPaths, const FVerseNameSet& FileDefinitionNames, FVerseFileDefinition& OutDefinition)
	{
		if (Definition.GetName().IsNull() || Definition.GetName().IsGenerated())
		{
			return false;
		}

		OutDefinition.Name = ToFString(Definition.AsNameStringView());
		if (VstDefinition)
		{
			OutDefinition.Declaration = GetDeclaration(*VstDefinition);
			OutDefinition.bInferred = !VstDefinition->GetOperandLeft()->IsA<::Verse::Vst::TypeSpec>();

			// A <localizes> definition needs a message literal as its value. The forwarding definition just refers to
			// the moved one, which still provides the localized message.
			if (Definition.HasAttributeClass(Program._localizes, Program))
			{
				OutDefinition.Declaration.ReplaceInline(TEXT("<localizes>"), TEXT(""), ESearchCase::CaseSensitive);
			}
		}

		// Structs, interfaces and enumerations stay usable in Verse code through the alias, but only classes get the
		// CoreRedirects that keep content referencing them loading.
		if (Definition.IsA<uLang::CClass>() || Definition.IsA<uLang::CEnumeration>() || Definition.IsA<uLang::CTypeAlias>())
		{
			OutDefinition.Kind = EVerseFileDefinitionKind::Type;
			// A published persistable type must keep its path and kind, so the alias at the old path fails the compatibility check.
			if (Definition.IsPersistenceCompatConstraint())
			{
				OutDefinition.bForwardable = false;
				OutDefinition.Reason = LOCTEXT("PersistableTypeNotForwardable", "is a persistable type.");
			}
			else
			{
				OutDefinition.bForwardable = true;
			}
		}
		else if (const uLang::CFunction* Function = Definition.AsNullable<uLang::CFunction>())
		{
			// The IR generator creates coercion thunks that aren't authored definitions.
			if (Function->IsCoercion() || !Function->GetAstNode())
			{
				return false;
			}
			FillFunction(*Function, OutDefinition);
		}
		else if (const uLang::CDataDefinition* DataDefinition = Definition.AsNullable<uLang::CDataDefinition>())
		{
			FillDataDefinition(*DataDefinition, OutDefinition);
		}
		else if (Definition.IsA<uLang::CModule>())
		{
			// The compiler marks a module as persistence constrained if persisted player data is defined in it or its submodules.
			if (Definition.IsPersistenceCompatConstraint())
			{
				OutDefinition.Reason = LOCTEXT("PersistentModuleNotForwardable", "is a module with persisted player data.");
			}
			else
			{
				OutDefinition.Reason = LOCTEXT("ModuleNotForwardable", "is a module.");
			}
		}
		else
		{
			OutDefinition.Reason = LOCTEXT("OtherNotForwardable", "is an unsupported kind of definition.");
		}

		if (OutDefinition.Declaration.IsEmpty() && OutDefinition.bForwardable)
		{
			OutDefinition.bForwardable = false;
			OutDefinition.Reason = LOCTEXT("NoDeclarationNotForwardable", "has no source.");
		}

		// The forwarding definition stays in the old module, and a module can't enclose the module its target moves
		// to, so anything less than public is out of its reach once the definition moved.
		OutDefinition.bIsPublic = Definition.DerivedAccessLevel()._Kind == uLang::SAccessLevel::EKind::Public;
		if (OutDefinition.bForwardable && !OutDefinition.bIsPublic)
		{
			OutDefinition.bForwardable = false;
			OutDefinition.Reason = LOCTEXT("NotPublicNotForwardable", "is not public.");
		}

		if (VstDefinition)
		{
			FVerseNameSet Identifiers;
			CollectIdentifiers(*VstDefinition->GetOperandLeft(), Identifiers);
			FVerseNameSet ParameterNames;
			for (const FVerseForwardingParameter& Parameter : OutDefinition.Parameters)
			{
				ParameterNames.Add(Parameter.Name);
			}
			for (const FString& Identifier : Identifiers)
			{
				if (!ParameterNames.Contains(Identifier) && !Identifier.Equals(OutDefinition.Name, ESearchCase::CaseSensitive))
				{
					OutDefinition.DeclarationNames.Add(Identifier);
				}
			}

			FVerseNameSet LocalNames = FileDefinitionNames;
			LocalNames.Append(ParameterNames);
			OutDefinition.DeclarationUsingPaths = GetDeclarationUsingPaths(Program, Identifiers, UsingPaths, LocalNames);
		}
		return true;
	}

	/** Adds the classes, enumerations and type aliases that type identifiers in Node and below name to OutTypes. */
	AUTORTFM_DISABLE static void CollectNamedTypes(const uLang::CSemanticProgram& Program, const uLang::CAstNode& Node, TArray<const uLang::CDefinition*>& OutTypes)
	{
		// Only three node types matter, so an if chain rather than a switch that would have to list every other one.
		const uLang::EAstNodeType NodeType = Node.GetNodeType();
		if (NodeType == uLang::EAstNodeType::Identifier_TypeAlias)
		{
			OutTypes.AddUnique(&static_cast<const uLang::CExprIdentifierTypeAlias&>(Node)._TypeAlias);
		}
		else if (NodeType == uLang::EAstNodeType::Identifier_Class)
		{
			if (const uLang::CClass* Class = static_cast<const uLang::CExprIdentifierClass&>(Node).GetClass(Program))
			{
				OutTypes.AddUnique(Class);
			}
		}
		else if (NodeType == uLang::EAstNodeType::Identifier_Enum)
		{
			if (const uLang::CEnumeration* Enumeration = static_cast<const uLang::CExprEnumerationType&>(Node).GetEnumeration(Program))
			{
				OutTypes.AddUnique(Enumeration);
			}
		}
		Node.VisitChildrenLambda([&Program, &OutTypes] AUTORTFM_DISABLE (const uLang::SAstVisitor&, const uLang::CAstNode& Child)
		{
			CollectNamedTypes(Program, Child, OutTypes);
		});
	}

	/** What the search for aliases needs to know about one file, and what it found. */
	struct FFileAliasQuery
	{
		/** The file's definitions in the build. Aliases among them move along with the types they name. */
		TSet<const uLang::CDefinition*> Definitions;
		/** The forwarded types among them, with their index in the file's definitions. */
		TMap<const uLang::CDefinition*, int32> ForwardableTypeIndices;
		/** The Verse paths of the type aliases outside the file that name a forwarded type, by its index in the file's definitions. */
		TMap<int32, TArray<FString>> AliasVersePathsByIndex;
	};

	/**
	 * Adds the type aliases that name a forwarded type of a file to the file's query, except for aliases in the type's own
	 * file. Aliases in the helper module of a forwarding file are skipped: the forwarding definition next to it refers to
	 * the type too. Packages built from their digest are searched too, but not Epic's API packages, which can't refer to
	 * user types. The program is searched once for all files, since that walks every user scope.
	 *
	 * The aliases' definitions are searched, not their types: resolving a type to its normal type skips the aliases on
	 * the way, and a type may only be named inside another type, as in "[]item". Each forwarding definition becomes an
	 * alias, and a type alias definition that names an alias only compiles if the named alias was analyzed first.
	 */
	AUTORTFM_DISABLE static void CollectAliasesOfTypes(const uLang::CSemanticProgram& Program, TArrayView<FFileAliasQuery> Queries)
	{
		struct FTypeOwner
		{
			int32 FileIndex;
			int32 DefinitionIndex;
		};
		TMap<const uLang::CDefinition*, FTypeOwner> OwnersByType;
		for (int32 FileIndex = 0; FileIndex < Queries.Num(); ++FileIndex)
		{
			for (const TPair<const uLang::CDefinition*, int32>& Pair : Queries[FileIndex].ForwardableTypeIndices)
			{
				OwnersByType.Add(Pair.Key, { FileIndex, Pair.Value });
			}
		}
		if (OwnersByType.IsEmpty())
		{
			return;
		}

		Program.IterateRecurseLogicalScopes([&Program, &Queries, &OwnersByType] AUTORTFM_DISABLE (const uLang::CLogicalScope& Scope)
		{
			const uLang::CAstPackage* Package = Scope.GetPackage();
			if (Package && (uLang::IsAPIScope(Package->_VerseScope) || (Package->_Role != uLang::EPackageRole::Source && Package->_Role != uLang::EPackageRole::External)))
			{
				return uLang::EVisitResult::SkipChildren;
			}
			if (ToFString(Scope.GetScopeName().AsStringView()).EndsWith(TEXT("_forwarding"), ESearchCase::CaseSensitive))
			{
				return uLang::EVisitResult::Continue;
			}

			for (const uLang::CTypeAlias* Alias : Scope.GetDefinitionsOfKind<uLang::CTypeAlias>())
			{
				const uLang::CExprTypeAliasDefinition* AliasDefinition = Alias->GetAstNode();
				if (!AliasDefinition || !AliasDefinition->Value())
				{
					continue;
				}

				TArray<const uLang::CDefinition*> NamedTypes;
				CollectNamedTypes(Program, *AliasDefinition->Value(), NamedTypes);
				for (const uLang::CDefinition* NamedType : NamedTypes)
				{
					const FTypeOwner* Owner = OwnersByType.Find(NamedType);
					if (Owner && !Queries[Owner->FileIndex].Definitions.Contains(Alias))
					{
						const FString ScopePath = ToFString(Alias->_EnclosingScope.GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator));
						AddUniqueVerseName(Queries[Owner->FileIndex].AliasVersePathsByIndex.FindOrAdd(Owner->DefinitionIndex), ScopePath / ToFString(Alias->AsNameStringView()));
					}
				}
			}
			return uLang::EVisitResult::Continue;
		});
	}

	/** The build manager of the editor's last Verse build, if it succeeded. Otherwise sets OutError, if given. */
	AUTORTFM_DISABLE static uLang::TSPtr<uLang::CProgramBuildManager> GetLastSuccessfulBuild(FText* OutError = nullptr)
	{
		ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
		if (!CompilerModule.GetLastResults()->bSuccess)
		{
			if (OutError)
			{
				*OutError = LOCTEXT("LastBuildFailed", "Last Verse build failed.");
			}
			return nullptr;
		}

		const TSharedPtr<ISolarisIde> EditorIde = CompilerModule.GetEditorIde();
		uLang::TSPtr<uLang::CProgramBuildManager> BuildManager = EditorIde ? EditorIde->GetBuildManager() : uLang::TSPtr<uLang::CProgramBuildManager>();
		if (!BuildManager.IsValid())
		{
			if (OutError)
			{
				*OutError = LOCTEXT("NoVerseProgram", "No Verse build available.");
			}
			return nullptr;
		}
		return BuildManager;
	}

	/**
	 * Whether the asset registry knows Verse files of Package, of the build's source project, that the build doesn't:
	 * files added since. The build lists a content package's files from the registry, see
	 * FSolarisModule::CreateProjectSource, so they're what the next build compiles. The registry learns of a file written
	 * to disk through its directory watcher, shortly after. Packages whose files the registry doesn't list count as
	 * unchanged. Removed and changed files are left to the fingerprint.
	 */
	AUTORTFM_DISABLE static bool HasPackageAddedFilesSinceBuild(const uLang::CSourcePackage& Package)
	{
		TArray<FName> RegistryFiles;
		IAssetRegistry::GetChecked().GetVerseFilesByPath(FName(TEXT("/") + ToFString(Package.GetName())), RegistryFiles, /*bRecursive*/ true);
		if (RegistryFiles.IsEmpty())
		{
			return false;
		}

		// The registry names a file by its long package name plus extension, e.g. "/Plugin/Folder/File.verse".
		TSet<FName> BuildFiles;
		Package._RootModule->VisitAll([&BuildFiles](const uLang::CSourceModule& Module)
		{
			for (const uLang::TSRef<uLang::ISourceSnippet>& Snippet : Module._SourceSnippets)
			{
				const FString FilePath = ToFString(Snippet->GetPath());
				FString PackageName;
				if (FPackageName::TryConvertFilenameToLongPackageName(FilePath, PackageName, /*OutFailureReason*/ nullptr, FPackageName::EConvertFlags::AllowDots))
				{
					BuildFiles.Add(FName(PackageName + FPaths::GetExtension(FilePath, /*bIncludeDot*/ true)));
				}
			}
			return true;
		});

		// The build makes snippets of the .verse files only: .vmodule files name modules and .digest.verse files are the digest.
		return Algo::AnyOf(RegistryFiles, [&BuildFiles](const FName RegistryFile)
		{
			const FString File = RegistryFile.ToString();
			return File.EndsWith(TEXT(".verse")) && !File.EndsWith(TEXT(".digest.verse")) && !BuildFiles.Contains(RegistryFile);
		});
	}

	/**
	 * Whether the sources of Package, of the build's source project, changed since the build: a Verse file was added, see
	 * HasPackageAddedFilesSinceBuild, or, like FSolarisModule::IncrementalizeProjectSource decides whether to compile a
	 * package again, its fingerprint, computed from its files on disk now, differs from the one the build computed. The
	 * fingerprint covers the files the build knew, so a removed or changed file changes it, but not an added one. The
	 * compiler also takes the fingerprints of the package's dependencies into account; forwarding only needs the
	 * package's own analysis. Without a fingerprint from the build, the package counts as unchanged, as the compiler
	 * takes it.
	 */
	AUTORTFM_DISABLE static bool HasPackageChangedSinceBuild(const uLang::CSourcePackage& Package)
	{
		if (HasPackageAddedFilesSinceBuild(Package))
		{
			return true;
		}
		const uLang::FSolFingerprint& BuildFingerprint = Package.GetPackageFingerprint();
		if (BuildFingerprint == uLang::FSolFingerprint::Zero)
		{
			return false;
		}
		uLang::TSRef<uLang::ISolFingerprintGenerator> Generator = uLang::TSRef<FBlake3FingerprintGenerator>::New();
		Package.GenerateFingerprint(Generator);
		return !(Generator->Finalize() == BuildFingerprint);
	}

	/**
	 * The package of the build's source project whose folder most closely holds the file or folder at Path, which doesn't
	 * have to exist, or null if none does.
	 */
	AUTORTFM_DISABLE static const uLang::CSourceProject::SPackage* FindSourcePackage(const uLang::CProgramBuildManager& BuildManager, const FString& Path)
	{
		FString FullPath = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(FullPath);
		const uLang::CSourceProject::SPackage* ClosestPackage = nullptr;
		FString ClosestPackageDir;
		for (const uLang::CSourceProject::SPackage& Package : BuildManager.GetSourceProject()->_Packages)
		{
			FString PackageDir = ToFString(Package._Package->GetDirPath());
			if (PackageDir.IsEmpty())
			{
				continue;
			}
			PackageDir = FPaths::ConvertRelativePathToFull(PackageDir);
			FPaths::NormalizeDirectoryName(PackageDir);
			if (PackageDir.Len() > ClosestPackageDir.Len() && FPaths::IsUnderDirectory(FullPath, PackageDir))
			{
				ClosestPackage = &Package;
				ClosestPackageDir = MoveTemp(PackageDir);
			}
		}
		return ClosestPackage;
	}

	/** How the build built a package. */
	enum class EPackageBuild : uint8
	{
		/** Compiled from source. */
		FromSource,
		/** From its digest, as an incremental build does for the packages that didn't change. A build of all packages compiles it from source. */
		FromDigest,
		/**
		 * From its digest, because it's loaded precompiled or holds native bindings, which only the first build compiles.
		 * A build of all packages doesn't compile it from source either.
		 */
		Precompiled,
	};

	/**
	 * How the build built Package, of the build's source project, and the package's name in OutPackageName. A package built
	 * from its digest is marked external.
	 */
	AUTORTFM_DISABLE static EPackageBuild GetPackageBuild(const uLang::CSourceProject::SPackage& Package, FString& OutPackageName)
	{
		if (Package._Package->GetSettings()._Role != uLang::EPackageRole::External)
		{
			return EPackageBuild::FromSource;
		}
		OutPackageName = ToFString(Package._Package->GetName());

		// The same packages FSolarisModule::IncrementalizeProjectSource keeps external in a build of all packages.
		const TSharedPtr<ISolarisIde> EditorIde = ISolarisLoadCompilerModule::Get().GetEditorIde();
		const TSharedPtr<ISolarisRuntime> Runtime = EditorIde ? EditorIde->GetRuntime() : nullptr;
		const bool bLoaded = Runtime && Runtime->IsCompiled(FName(*OutPackageName)) == ::Verse::EVersePackageCompiled::Loaded;
		return bLoaded || Package._Package->GetSettings()._VniDestDir.IsSet() ? EPackageBuild::Precompiled : EPackageBuild::FromDigest;
	}

	/** Verse identifiers are ASCII letters, digits and underscores. */
	static bool IsIdentifierChar(const TCHAR Char)
	{
		return (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('A') && Char <= TEXT('Z'))
			|| (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('_');
	}

	/** Turns Base into a Verse identifier, which doesn't start with a digit. */
	static FString MakeIdentifier(const FString& Base)
	{
		FString Identifier;
		Identifier.Reserve(Base.Len() + 1);
		for (const TCHAR Char : Base)
		{
			Identifier.AppendChar(IsIdentifierChar(Char) ? Char : TEXT('_'));
		}
		if (Identifier.IsEmpty() || (Identifier[0] >= TEXT('0') && Identifier[0] <= TEXT('9')))
		{
			Identifier.InsertAt(0, TEXT('_'));
		}
		return Identifier;
	}

	/**
	 * Types qualified with the old scope that are declared by the moved file now live in the new scope.
	 * Other types of the old scope stay where they are, so only exact qualified names of moved types are replaced.
	 */
	static FString RetargetQualifiedTypes(const FString& QualifiedCode, const FVerseFileContents& Contents, const FString& NewScopeVersePath)
	{
		FString Result = QualifiedCode;
		for (const FVerseFileDefinition& Definition : Contents.Definitions)
		{
			if (Definition.Kind != EVerseFileDefinitionKind::Type)
			{
				continue;
			}

			const FString OldName = FString::Printf(TEXT("(%s:)%s"), *Contents.ScopeVersePath, *Definition.Name);
			const FString NewName = FString::Printf(TEXT("(%s:)%s"), *NewScopeVersePath, *Definition.Name);
			int32 SearchFrom = 0;
			for (int32 Found = Result.Find(OldName, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
				Found != INDEX_NONE;
				Found = Result.Find(OldName, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom))
			{
				const int32 End = Found + OldName.Len();
				if (End < Result.Len() && IsIdentifierChar(Result[End]))
				{
					SearchFrom = End;
					continue;
				}
				Result = Result.Left(Found) + NewName + Result.Mid(End);
				SearchFrom = Found + NewName.Len();
			}
		}
		return Result;
	}

	static FString BuildArguments(const FVerseFileDefinition& Definition)
	{
		TArray<FString> Arguments;
		Arguments.Reserve(Definition.Parameters.Num());
		for (const FVerseForwardingParameter& Parameter : Definition.Parameters)
		{
			Arguments.Add(Parameter.bNamed ? FString::Printf(TEXT("?%s := %s"), *Parameter.Name, *Parameter.Name) : Parameter.Name);
		}
		const FString Joined = FString::Join(Arguments, TEXT(", "));
		return Definition.bDecides ? FString::Printf(TEXT("[%s]"), *Joined) : FString::Printf(TEXT("(%s)"), *Joined);
	}

	/** Adds every scope a qualified type refers to, e.g. "/a.com/b" for "[](/a.com/b:)item". */
	static void CollectQualifiedScopes(const FString& QualifiedCode, FVerseNameSet& OutScopes)
	{
		for (int32 Start = QualifiedCode.Find(TEXT("(/"), ESearchCase::CaseSensitive); Start != INDEX_NONE;)
		{
			const int32 End = QualifiedCode.Find(TEXT(":)"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
			if (End == INDEX_NONE)
			{
				break;
			}
			OutScopes.Add(QualifiedCode.Mid(Start + 1, End - Start - 1));
			Start = QualifiedCode.Find(TEXT("(/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, End);
		}
	}

	/** The path between the braces of an authored `using { /a.com/b }` or `using { b }`, or empty if there are none. */
	static FString GetUsingBracedPath(const FString& Using)
	{
		int32 Open = INDEX_NONE;
		int32 Close = INDEX_NONE;
		if (!Using.FindChar(TEXT('{'), Open) || !Using.FindLastChar(TEXT('}'), Close) || Close < Open)
		{
			return FString();
		}
		return Using.Mid(Open + 1, Close - Open - 1).TrimStartAndEnd();
	}

	/** The path of an authored `using { /a.com/b }`, or empty if it isn't an absolute path. */
	static FString GetUsingPath(const FString& Using)
	{
		const FString Path = GetUsingBracedPath(Using);
		return Path.StartsWith(TEXT("/")) ? Path : FString();
	}

	/** The path of the module Using imports, or empty if it doesn't import a module or can't be matched. */
	static FString GetUsingModulePath(const FVerseFileUsing& Using)
	{
		return Using.ModuleVersePath.IsEmpty() ? GetUsingPath(Using.Code) : Using.ModuleVersePath;
	}

	/** The scopes the qualified types of Forwardable refer to, except the old scope, which is in view anyway. */
	static FVerseNameSet GetReferencedScopes(const FVerseFileContents& Contents, TConstArrayView<const FVerseFileDefinition*> Forwardable)
	{
		FVerseNameSet ReferencedScopes;
		for (const FVerseFileDefinition* Definition : Forwardable)
		{
			CollectQualifiedScopes(Definition->QualifiedType, ReferencedScopes);
			for (const FVerseForwardingParameter& Parameter : Definition->Parameters)
			{
				CollectQualifiedScopes(Parameter.QualifiedType, ReferencedScopes);
			}
		}
		// Moved types are forwarded under their own names.
		ReferencedScopes.Remove(Contents.ScopeVersePath);
		return ReferencedScopes;
	}

	/**
	 * The file's usings that the forwarding definitions need: the names in their copied declarations and the qualified
	 * types of the helper module have to resolve. Usings that don't import a module are kept since they can't be matched.
	 * A using of the new scope is dropped because importing it next to the forwarding definitions would make each one
	 * ambiguous with its target; definitions whose declarations need it aren't forwarded.
	 */
	static TArray<const FVerseFileUsing*> GetNeededUsings(const FVerseFileContents& Contents, TConstArrayView<const FVerseFileDefinition*> Forwardable,
		const FString& NewScopeVersePath, const FVerseNameSet& ReferencedScopes)
	{
		FVerseNameSet DeclarationUsingPaths;
		for (const FVerseFileDefinition* Definition : Forwardable)
		{
			DeclarationUsingPaths.Append(Definition->DeclarationUsingPaths);
		}

		TArray<const FVerseFileUsing*> NeededUsings;
		for (const FVerseFileUsing& Using : Contents.Usings)
		{
			const FString UsingPath = GetUsingModulePath(Using);
			if (UsingPath.Equals(NewScopeVersePath, ESearchCase::CaseSensitive))
			{
				continue;
			}
			// A scope below an imported one is in view along with it.
			const bool bNeeded = UsingPath.IsEmpty() || DeclarationUsingPaths.Contains(UsingPath) || Algo::AnyOf(ReferencedScopes, [&UsingPath](const FString& Scope)
			{
				return IsSameOrBelowVersePath(Scope, UsingPath);
			});
			if (bNeeded)
			{
				NeededUsings.Add(&Using);
			}
		}
		return NeededUsings;
	}

	/**
	 * The scopes the helper module has to import besides the new scope: qualified names only resolve for scopes that are
	 * in view, and a type the file names through an alias it imported can resolve to a type of a scope the file doesn't
	 * import. Scopes that NeededUsings, the new scope or the old scope already bring into view are left out, and so are
	 * scopes below another one that is imported. Importing them into the helper rather than at the top level keeps the
	 * names in the copied declarations resolving as they did in the file.
	 */
	static TArray<FString> GetHelperUsingPaths(const FString& OldScopeVersePath, const FString& NewScopeVersePath, const FVerseNameSet& ReferencedScopes,
		TConstArrayView<const FVerseFileUsing*> NeededUsings)
	{
		TArray<FString> ViewedScopes = { OldScopeVersePath, NewScopeVersePath };
		for (const FVerseFileUsing* Using : NeededUsings)
		{
			FString UsingPath = GetUsingModulePath(*Using);
			if (!UsingPath.IsEmpty())
			{
				ViewedScopes.Add(MoveTemp(UsingPath));
			}
		}

		// A scope sorts before the scopes below it.
		TArray<FString> SortedScopes = ReferencedScopes.Array();
		SortedScopes.Sort([](const FString& Left, const FString& Right) { return Left.Compare(Right, ESearchCase::CaseSensitive) < 0; });
		TArray<FString> HelperUsingPaths;
		for (const FString& Scope : SortedScopes)
		{
			const auto IsInView = [&Scope](const FString& ViewedScope) { return IsSameOrBelowVersePath(Scope, ViewedScope); };
			if (!Algo::AnyOf(ViewedScopes, IsInView) && !Algo::AnyOf(HelperUsingPaths, IsInView))
			{
				HelperUsingPaths.Add(Scope);
			}
		}
		return HelperUsingPaths;
	}

	/**
	 * The Verse path of the module a relative `using { b }` imports, looked up like the compiler does from the module at
	 * ScopeVersePath outward. Empty for absolute paths, which are read from the code, and if no such module is known.
	 */
	AUTORTFM_DISABLE static FString ResolveRelativeUsingPath(const uLang::CSemanticProgram& Program, const FString& ScopeVersePath, const FString& UsingCode)
	{
		const FString Path = GetUsingBracedPath(UsingCode);
		if (Path.IsEmpty() || Path.StartsWith(TEXT("/")))
		{
			return FString();
		}
		for (FString Scope = ScopeVersePath; ; )
		{
			const FString Candidate = Scope + TEXT("/") + Path;
			if (FindModule(Program, Candidate))
			{
				return Candidate;
			}
			if (Scope.IsEmpty())
			{
				return FString();
			}
			int32 Slash = INDEX_NONE;
			Scope.FindLastChar(TEXT('/'), Slash);
			Scope.LeftInline(FMath::Max(Slash, 0));
		}
	}

	/**
	 * Adds the `using` expressions of VstSnippet, as the build compiled it, to OutUsings, with the modules the build
	 * resolved them to. The module of a relative path the build didn't resolve is looked up from ScopeVersePath.
	 */
	AUTORTFM_DISABLE static void CollectUsings(const uLang::CSemanticProgram& Program, const ::Verse::Vst::Snippet& VstSnippet, const FString& ScopeVersePath, TArray<FVerseFileUsing>& OutUsings)
	{
		for (const ::Verse::Vst::TNodeRef<::Verse::Vst::Node>& Child : VstSnippet.GetChildren())
		{
			const ::Verse::Vst::Macro* Macro = Child->AsNullable<::Verse::Vst::Macro>();
			const ::Verse::Vst::Identifier* MacroName = Macro ? Macro->GetName()->AsNullable<::Verse::Vst::Identifier>() : nullptr;
			if (!MacroName || !(MacroName->GetSourceText() == "using"))
			{
				continue;
			}

			FVerseFileUsing& Using = OutUsings.AddDefaulted_GetRef();
			Using.Code = ToFString(::Verse::PrettyPrintVst(Child));
			Using.Code.TrimStartAndEndInline();

			const uLang::CAstNode* UsingAst = Child->GetMappedAstNode();
			const uLang::CModule* UsingModule = UsingAst && UsingAst->GetNodeType() == uLang::EAstNodeType::Definition_Using
				? static_cast<const uLang::CExprUsing*>(UsingAst)->_Module
				: nullptr;
			Using.ModuleVersePath = UsingModule
				? ToFString(UsingModule->GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator))
				: ResolveRelativeUsingPath(Program, ScopeVersePath, Using.Code);
		}
	}

	/**
	 * Whether GenerateForwardingFile wrote the definition named Name: a forwarding definition, whose value refers to its
	 * target in the helper module, or the helper module itself.
	 */
	AUTORTFM_DISABLE static bool IsPlacedByMove(const FString& Name, const ::Verse::Vst::Definition* VstDefinition)
	{
		if (!VstDefinition)
		{
			return false;
		}
		FString Value = ToFString(::Verse::PrettyPrintVst(VstDefinition->GetOperandRight()));
		Value.TrimStartAndEndInline();
		if (Name.EndsWith(TEXT("_forwarding"), ESearchCase::CaseSensitive) && Value.StartsWith(TEXT("module"), ESearchCase::CaseSensitive))
		{
			return true;
		}
		return Value.Contains(TEXT("_forwarding.") + Name + TEXT("_forwarding_target"), ESearchCase::CaseSensitive);
	}

	/** A top-level definition of a file. */
	struct FFileDefinitionSource
	{
		FString Name;
		/** The definition in the build. */
		const uLang::CDefinition* Definition = nullptr;
		/** The definition's syntax tree, as the build compiled it, if known. */
		const ::Verse::Vst::Definition* VstDefinition = nullptr;
	};

	/**
	 * Adds the definitions of Sources, in their order, to OutContents, whose usings have to be set already, and what
	 * the search for aliases needs to know about them to OutAliasQuery.
	 */
	AUTORTFM_DISABLE static void FillFileDefinitions(const uLang::CSemanticProgram& Program, TConstArrayView<FFileDefinitionSource> Sources,
		FVerseFileContents& OutContents, FFileAliasQuery& OutAliasQuery)
	{
		TArray<FString> UsingPaths;
		for (const FVerseFileUsing& Using : OutContents.Usings)
		{
			FString UsingPath = GetUsingModulePath(Using);
			if (!UsingPath.IsEmpty())
			{
				UsingPaths.Add(MoveTemp(UsingPath));
			}
		}
		// Names the file defines itself resolve to its own definitions, or to their forwarding definitions after the move.
		FVerseNameSet FileDefinitionNames;
		for (const FFileDefinitionSource& Source : Sources)
		{
			FileDefinitionNames.Add(Source.Name);
		}

		for (const FFileDefinitionSource& Source : Sources)
		{
			OutAliasQuery.Definitions.Add(Source.Definition);
			FVerseFileDefinition FileDefinition;
			if (FillDefinition(Program, *Source.Definition, Source.VstDefinition, UsingPaths, FileDefinitionNames, FileDefinition))
			{
				// Forwarding a definition an earlier move left behind would only chain the forwarding.
				if (IsPlacedByMove(Source.Name, Source.VstDefinition))
				{
					FileDefinition.bForwardable = false;
					FileDefinition.Reason = LOCTEXT("PlacedByMoveNotForwardable", "was placed by a previous move.");
					FileDefinition.bPlacedByMove = true;
				}
				if (FileDefinition.Kind == EVerseFileDefinitionKind::Type && FileDefinition.bForwardable)
				{
					OutAliasQuery.ForwardableTypeIndices.Add(Source.Definition, OutContents.Definitions.Num());
				}
				OutContents.Definitions.Add(MoveTemp(FileDefinition));
			}
		}
	}

	/** The syntax tree of Definition as the build compiled it, or null if it has none, e.g. for a generated definition. */
	AUTORTFM_DISABLE static const ::Verse::Vst::Definition* GetVstDefinition(const uLang::CDefinition& Definition)
	{
		const uLang::CExpressionBase* AstNode = Definition.GetAstNode();
		const ::Verse::Vst::Node* VstNode = AstNode ? AstNode->GetMappedVstNode() : nullptr;
		return VstNode ? VstNode->GetParentOfType<::Verse::Vst::Definition>() : nullptr;
	}

	/** Whether GetCompiledFileContents gathered the contents of a file. */
	enum class ECompiledFileContents : uint8
	{
		Gathered,
		/** The file's contents can't be gathered, see the error. */
		Failed,
		/** The build didn't compile the file from source, because the file is newer than the build or the build built its package from its digest. A build of all packages would. */
		NeedsFullBuild,
	};

	/**
	 * Gathers the definitions of the file at FilePath from the build's analysis of it, which it only has if it compiled the
	 * file from source. Sets OutError if it fails for a reason a build of all packages doesn't fix, such as the package
	 * being precompiled. With bNamesOnly, only the file's module and the names of its definitions are gathered.
	 * The aliases that name the file's types are left to CollectAliasesOfTypes, with OutAliasQuery.
	 */
	AUTORTFM_DISABLE static ECompiledFileContents GetCompiledFileContents(const uLang::CProgramBuildManager& BuildManager, const FString& FilePath, const bool bNamesOnly,
		FVerseFileContents& OutContents, FFileAliasQuery& OutAliasQuery, FText& OutError)
	{
		const FString AbsolutePath = FPaths::ConvertRelativePathToFull(FilePath);
		const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(FULangConversionUtils::FStringToULangStr(AbsolutePath));
		// The syntax tree of a package built from its digest only holds the digest, not the package's files.
		const ::Verse::Vst::Snippet* VstSnippet = BuildManager.GetProjectVst()->FindSnippetByFilePath(NormalizedPath);
		const uLang::CAstNode* SnippetAstNode = VstSnippet ? VstSnippet->GetMappedAstNode() : nullptr;
		const uLang::CSnippet* Snippet = SnippetAstNode && SnippetAstNode->GetNodeType() == uLang::EAstNodeType::Context_Snippet
			? static_cast<const uLang::CExprSnippet*>(SnippetAstNode)->_SemanticSnippet
			: nullptr;
		const uLang::CAstPackage* Package = Snippet ? Snippet->GetPackage() : nullptr;
		if (!Package || Package->_Role != uLang::EPackageRole::Source)
		{
			const uLang::CSourceProject::SPackage* SourcePackage = FindSourcePackage(BuildManager, FilePath);
			FString PackageName;
			if (SourcePackage && GetPackageBuild(*SourcePackage, PackageName) == EPackageBuild::Precompiled)
			{
				OutError = FText::Format(LOCTEXT("FilePrecompiled", "Not compiled from source: its package \"{0}\" is precompiled."), FText::FromString(PackageName));
				return ECompiledFileContents::Failed;
			}
			return ECompiledFileContents::NeedsFullBuild;
		}

		// Computed like GetQualifiedNameString does for the file's definitions, so qualified types can be matched against it.
		OutContents.ScopeVersePath = ToFString(Snippet->GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator));

		// Sorting uLang pointers directly would let argument-dependent lookup find uLang::Invoke next to UE's Invoke.
		struct FOrderedDefinition
		{
			int32 Ordinal;
			const uLang::CDefinition* Definition;
		};
		TArray<FOrderedDefinition> OrderedDefinitions;
		for (const uLang::TSRef<uLang::CDefinition>& Definition : Snippet->GetLogicalScope().GetDefinitions())
		{
			// A module is declared by the files that hold one of its parts.
			bool bDeclaredInFile = &Definition->_EnclosingScope == Snippet;
			if (const uLang::CModule* Module = Definition->AsNullable<uLang::CModule>())
			{
				bDeclaredInFile = false;
				for (const uLang::CModulePart* Part : Module->GetParts())
				{
					bDeclaredInFile |= Part && Part->GetSnippet() == Snippet;
				}
			}
			if (bDeclaredInFile)
			{
				OrderedDefinitions.Add({ Definition->_ParentScopeOrdinal, &*Definition });
			}
		}
		OrderedDefinitions.StableSort([](const FOrderedDefinition& Left, const FOrderedDefinition& Right) { return Left.Ordinal < Right.Ordinal; });

		if (bNamesOnly)
		{
			for (const FOrderedDefinition& OrderedDefinition : OrderedDefinitions)
			{
				if (!OrderedDefinition.Definition->GetName().IsNull() && !OrderedDefinition.Definition->GetName().IsGenerated())
				{
					OutContents.Definitions.AddDefaulted_GetRef().Name = ToFString(OrderedDefinition.Definition->AsNameStringView());
				}
			}
			return ECompiledFileContents::Gathered;
		}

		const uLang::CSemanticProgram& Program = *BuildManager.GetProgramContext()._Program;
		CollectUsings(Program, *VstSnippet, OutContents.ScopeVersePath, OutContents.Usings);

		TArray<FFileDefinitionSource> Sources;
		Sources.Reserve(OrderedDefinitions.Num());
		for (const FOrderedDefinition& OrderedDefinition : OrderedDefinitions)
		{
			Sources.Add({ ToFString(OrderedDefinition.Definition->AsNameStringView()), OrderedDefinition.Definition, GetVstDefinition(*OrderedDefinition.Definition) });
		}
		FillFileDefinitions(Program, Sources, OutContents, OutAliasQuery);
		return ECompiledFileContents::Gathered;
	}
}

namespace UE::Verse
{
	TSharedPtr<IPlugin> FindPluginContainingPath(const FString& Path)
	{
		FString PackagePath = Path;
		// Without a trailing slash, the conversion takes a directory's last segment for a file name and a dot in it for an extension.
		if (IFileManager::Get().DirectoryExists(*PackagePath) && !PackagePath.EndsWith(TEXT("/")))
		{
			PackagePath += TEXT("/");
		}

		FString PackageName;
		if (!FPackageName::TryConvertFilenameToLongPackageName(PackagePath, PackageName, /*OutFailureReason*/ nullptr, FPackageName::EConvertFlags::AllowDots))
		{
			return nullptr;
		}
		return IPluginManager::Get().FindEnabledPlugin(FPackageName::SplitPackageNameRoot(PackageName, /*OutRelativePath*/ nullptr));
	}

	FString GetFolderModuleVersePath(const FString& FolderPath)
	{
		const TSharedPtr<IPlugin> Plugin = FindPluginContainingPath(FolderPath);
		if (!Plugin || Plugin->GetVersePath().IsEmpty())
		{
			return FString();
		}

		FString ContentDir = FPaths::ConvertRelativePathToFull(Plugin->GetContentDir());
		FPaths::NormalizeDirectoryName(ContentDir);
		FString FolderDir = FPaths::ConvertRelativePathToFull(FolderPath);
		FPaths::NormalizeDirectoryName(FolderDir);
		if (!FPaths::IsUnderDirectory(FolderDir, ContentDir))
		{
			return FString();
		}
		FString RelativeDir = FolderDir.RightChop(ContentDir.Len());
		RelativeDir.TrimCharInline(TEXT('/'), nullptr);
		return RelativeDir.IsEmpty() ? Plugin->GetVersePath() : Plugin->GetVersePath() / RelativeDir;
	}

	FString GetFolderScopeVersePath(const FString& FilePath)
	{
		return GetFolderModuleVersePath(FPaths::GetPath(FilePath));
	}

	bool IsSameOrBelowVersePath(const FString& VersePath, const FString& OuterVersePath)
	{
		return VersePath.Equals(OuterVersePath, ESearchCase::CaseSensitive) || VersePath.StartsWith(OuterVersePath + TEXT("/"), ESearchCase::CaseSensitive);
	}

	bool IsBuildCurrentFor(TConstArrayView<FString> Paths)
	{
		AutoRTFM::UnreachableIfClosed();
		using namespace Private;

		const uLang::TSPtr<uLang::CProgramBuildManager> BuildManager = GetLastSuccessfulBuild();
		if (!BuildManager.IsValid())
		{
			return true;
		}

		TSet<const uLang::CSourcePackage*> CheckedPackages;
		for (const FString& Path : Paths)
		{
			const uLang::CSourceProject::SPackage* Package = FindSourcePackage(*BuildManager, Path);
			if (!Package)
			{
				continue;
			}
			bool bAlreadyChecked = false;
			CheckedPackages.Add(Package->_Package.Get(), &bAlreadyChecked);
			if (bAlreadyChecked)
			{
				continue;
			}

			FString PackageName;
			const EPackageBuild PackageBuild = GetPackageBuild(*Package, PackageName);
			if (PackageBuild == EPackageBuild::FromDigest || (PackageBuild == EPackageBuild::FromSource && HasPackageChangedSinceBuild(*Package->_Package)))
			{
				return false;
			}
		}
		return true;
	}

	bool HasUsableBuild(FText* OutError)
	{
		AutoRTFM::UnreachableIfClosed();
		return Private::GetLastSuccessfulBuild(OutError).IsValid();
	}

	bool GetFileContents(TConstArrayView<FVerseFileQuery> Files, TArray<FVerseFileContents>& OutContents, FVerseFileContentsErrors* OutErrors)
	{
		AutoRTFM::UnreachableIfClosed();
		using namespace Private;

		OutContents.Reset();
		OutContents.SetNum(Files.Num());
		if (OutErrors)
		{
			*OutErrors = FVerseFileContentsErrors();
			OutErrors->ContentErrors.SetNum(Files.Num());
		}

		const uLang::TSPtr<uLang::CProgramBuildManager> BuildManager = GetLastSuccessfulBuild(OutErrors ? &OutErrors->BuildError : nullptr);
		if (!BuildManager.IsValid())
		{
			return false;
		}

		TArray<FFileAliasQuery> AliasQueries;
		AliasQueries.SetNum(Files.Num());
		TArray<FVerseFileContents*> GatheredFiles;
		for (int32 Index = 0; Index < Files.Num(); ++Index)
		{
			FText ContentError;
			const ECompiledFileContents Result = GetCompiledFileContents(*BuildManager, Files[Index].FilePath, Files[Index].bNamesOnly, OutContents[Index], AliasQueries[Index], ContentError);
			if (Result == ECompiledFileContents::NeedsFullBuild)
			{
				// The other files' contents would only be gathered to be discarded.
				OutContents.Reset();
				if (OutErrors)
				{
					*OutErrors = FVerseFileContentsErrors();
					OutErrors->BuildError = LOCTEXT("MissingBuildData", "Missing build data. Non-incremental build required.");
				}
				return false;
			}
			if (Result == ECompiledFileContents::Gathered)
			{
				GatheredFiles.Add(&OutContents[Index]);
			}
			else if (OutErrors)
			{
				OutErrors->ContentErrors[Index] = MoveTemp(ContentError);
			}
		}

		// Before the aliases are searched for, so only the types that are forwarded are searched for.
		ExcludeDefinitionsWithUnresolvableDeclarations(GatheredFiles);
		for (int32 Index = 0; Index < Files.Num(); ++Index)
		{
			for (auto It = AliasQueries[Index].ForwardableTypeIndices.CreateIterator(); It; ++It)
			{
				if (!OutContents[Index].Definitions[It.Value()].bForwardable)
				{
					It.RemoveCurrent();
				}
			}
		}
		CollectAliasesOfTypes(*BuildManager->GetProgramContext()._Program, AliasQueries);

		// Forwarding a type that aliases already refer to would chain aliases. Currently, we cannot guarantee that they are
		// compiled in the right order (SOL-8791). The definitions whose declarations refer to such a type aren't forwarded
		// either.
		bool bHasAliasedTypes = false;
		for (int32 Index = 0; Index < Files.Num(); ++Index)
		{
			for (const TPair<int32, TArray<FString>>& Pair : AliasQueries[Index].AliasVersePathsByIndex)
			{
				FVerseFileDefinition& Definition = OutContents[Index].Definitions[Pair.Key];
				Definition.bForwardable = false;
				Definition.Reason = FText::Format(LOCTEXT("AliasedNotForwardable", "is already aliased by {0}."),
					FText::FromString(TEXT("\"") + FString::Join(Pair.Value, TEXT("\", \"")) + TEXT("\"")));
				bHasAliasedTypes = true;
			}
		}
		if (bHasAliasedTypes)
		{
			ExcludeDefinitionsWithUnresolvableDeclarations(GatheredFiles);
		}
		return true;
	}

	bool IsAtLeastAsAccessible(const FString& ModuleVersePath, const FString& OtherModuleVersePath)
	{
		AutoRTFM::UnreachableIfClosed();
		using namespace Private;

		const uLang::TSPtr<uLang::CProgramBuildManager> BuildManager = GetLastSuccessfulBuild();
		if (!BuildManager.IsValid())
		{
			return false;
		}
		const uLang::CSemanticProgram& Program = *BuildManager->GetProgramContext()._Program;

		TArray<FString> Segments;
		ModuleVersePath.ParseIntoArray(Segments, TEXT("/"));
		TArray<FString> OtherSegments;
		OtherModuleVersePath.ParseIntoArray(OtherSegments, TEXT("/"));
		int32 NumSharedSegments = 0;
		while (NumSharedSegments < Segments.Num() && NumSharedSegments < OtherSegments.Num()
			&& Segments[NumSharedSegments].Equals(OtherSegments[NumSharedSegments], ESearchCase::CaseSensitive))
		{
			++NumSharedSegments;
		}

		// The module whose code, and that of the modules below it, can access the module of Path's segments, unset if code
		// anywhere can. An internal module limits access to its parent module, and a module scoped to a single module to
		// that one, such as the asset modules a project's root module scopes; the narrowest limit counts. Fails for access
		// that isn't such a region, on the modules the paths don't share.
		auto GetAccessRegion = [&Program, NumSharedSegments] AUTORTFM_DISABLE (TConstArrayView<FString> PathSegments, TOptional<FString>& OutRegion) -> bool
		{
			OutRegion.Reset();
			FString Path;
			for (int32 Index = 0; Index < PathSegments.Num(); ++Index)
			{
				const FString ParentPath = Path;
				Path += TEXT("/") + PathSegments[Index];
				const uLang::CModule* Module = FindModule(Program, Path);
				const uLang::SAccessLevel Access = Module ? Module->DerivedAccessLevel() : uLang::SAccessLevel(uLang::SAccessLevel::EKind::Internal);
				TOptional<FString> Limit;
				if (Access._Kind == uLang::SAccessLevel::EKind::Internal)
				{
					Limit = ParentPath;
				}
				else if (Access._Kind == uLang::SAccessLevel::EKind::Scoped && Access._Scopes.Num() == 1 && Access._Scopes[0] && Access._UnresolvedScopePaths.Num() == 0)
				{
					Limit = ToFString(Access._Scopes[0]->GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator));
				}
				else if (Access._Kind != uLang::SAccessLevel::EKind::Public)
				{
					if (Index >= NumSharedSegments)
					{
						return false;
					}
					continue;
				}

				if (!Limit.IsSet())
				{
					continue;
				}
				if (!OutRegion.IsSet() || IsSameOrBelowVersePath(*Limit, *OutRegion))
				{
					OutRegion = MoveTemp(Limit);
				}
				else if (!IsSameOrBelowVersePath(*OutRegion, *Limit))
				{
					// Two regions apart from each other leave no code that can access the module, which can't be compared.
					return false;
				}
			}
			return true;
		};

		TOptional<FString> Region;
		TOptional<FString> OtherRegion;
		if (!GetAccessRegion(Segments, Region) || !GetAccessRegion(OtherSegments, OtherRegion))
		{
			return false;
		}
		// The module's region has to hold the other module's.
		return !Region.IsSet() || (OtherRegion.IsSet() && IsSameOrBelowVersePath(*OtherRegion, *Region));
	}

	TOptional<bool> CanAccessModule(const FString& RootVersePath, const FString& ModuleVersePath, const FString& AccessorVersePath, FText* OutError)
	{
		AutoRTFM::UnreachableIfClosed();
		using namespace Private;

		if (!IsSameOrBelowVersePath(ModuleVersePath, RootVersePath))
		{
			if (OutError)
			{
				*OutError = FText::Format(LOCTEXT("ModuleNotUnderRoot", "Module outside of \"{1}\": \"{0}\""), FText::FromString(ModuleVersePath), FText::FromString(RootVersePath));
			}
			return {};
		}

		const uLang::TSPtr<uLang::CProgramBuildManager> BuildManager = GetLastSuccessfulBuild(OutError);
		if (!BuildManager.IsValid())
		{
			return {};
		}
		const uLang::CSemanticProgram& Program = *BuildManager->GetProgramContext()._Program;

		const uLang::CModule* Accessor = FindModule(Program, AccessorVersePath);
		if (!Accessor)
		{
			if (OutError)
			{
				*OutError = FText::Format(LOCTEXT("AccessorNotFound", "Module not in the last Verse build: \"{0}\""), FText::FromString(AccessorVersePath));
			}
			return {};
		}

		// The root module counts too: a package can scope its root module to some modules instead of making it public.
		TArray<FString> Segments;
		ModuleVersePath.RightChop(RootVersePath.Len()).ParseIntoArray(Segments, TEXT("/"));
		FString Path = RootVersePath;
		for (int32 Index = -1; Index < Segments.Num(); ++Index)
		{
			const FString ParentPath = Path;
			if (Index >= 0)
			{
				Path += TEXT("/") + Segments[Index];
			}
			const uLang::CModule* Module = FindModule(Program, Path);
			if (Module)
			{
				if (!Module->IsAccessibleFrom(*Accessor))
				{
					return false;
				}
			}
			// A new folder module is internal, which, like the compiler's CScope::IsAccessibleFrom, its parent module and the
			// modules below that can access.
			else if (Index < 0 || !IsSameOrBelowVersePath(AccessorVersePath, ParentPath))
			{
				return false;
			}
		}
		return true;
	}

	void ExcludeDefinitionsWithUnresolvableDeclarations(TConstArrayView<FVerseFileContents*> Files)
	{
		using namespace Private;

		// The modules whose definitions each file's declarations can refer to by name: the file's own and those it imports.
		TArray<TArray<FString>> VisibleModules;
		for (const FVerseFileContents* File : Files)
		{
			TArray<FString>& Modules = VisibleModules.AddDefaulted_GetRef();
			Modules.Add(File->ScopeVersePath);
			for (const FVerseFileUsing& Using : File->Usings)
			{
				FString UsingPath = GetUsingModulePath(Using);
				if (!UsingPath.IsEmpty())
				{
					Modules.Add(MoveTemp(UsingPath));
				}
			}
		}

		// Excluding a definition can leave others referring to it, so this repeats until nothing changes.
		for (bool bChanged = true; bChanged; )
		{
			bChanged = false;

			// The names in each module under which a moved file declares a definition no forwarding definition keeps at the old
			// location. Overloads share their name, and which one a declaration refers to isn't known, so the name counts as
			// not forwarded if any of them isn't.
			TVerseNameMap<FVerseNameSet> UnforwardableNamesByModule;
			for (const FVerseFileContents* File : Files)
			{
				for (const FVerseFileDefinition& Definition : File->Definitions)
				{
					if (!Definition.bForwardable)
					{
						UnforwardableNamesByModule.FindOrAdd(File->ScopeVersePath).Add(Definition.Name);
					}
				}
			}

			for (int32 FileIndex = 0; FileIndex < Files.Num(); ++FileIndex)
			{
				for (FVerseFileDefinition& Definition : Files[FileIndex]->Definitions)
				{
					if (!Definition.bForwardable)
					{
						continue;
					}
					for (const FString& Name : Definition.DeclarationNames)
					{
						const bool bUnforwardable = Algo::AnyOf(VisibleModules[FileIndex], [&Name, &UnforwardableNamesByModule](const FString& Module)
						{
							const FVerseNameSet* UnforwardableNames = UnforwardableNamesByModule.Find(Module);
							return UnforwardableNames && UnforwardableNames->Contains(Name);
						});
						if (bUnforwardable)
						{
							Definition.bForwardable = false;
							Definition.Reason = FText::Format(LOCTEXT("RefersToUnforwardableNotForwardable", "refers to \"{0}\", which isn't forwarded."), FText::FromString(Name));
							bChanged = true;
							break;
						}
					}
				}
			}
		}
	}

	FString GenerateForwardingFile(const FVerseFileContents& Contents, const FString& FileName, const FString& NewScopeVersePath)
	{
		using namespace Private;

		// The targets are reached through a helper module with its own `using`: importing the new scope at the top
		// level would make every forwarding definition ambiguous with its target, and qualified names only resolve
		// for scopes that are in view. Inside the helper, the forwarding definitions of the enclosing module are in
		// view as well, so the targets are referred to by qualified name.
		const FString HelperModule = MakeIdentifier(FPaths::GetBaseFilename(FileName)) + TEXT("_forwarding");
		const FString Qualifier = FString::Printf(TEXT("(%s:)"), *NewScopeVersePath);
		const TCHAR* Indent = TEXT("    ");

		TArray<const FVerseFileDefinition*> Forwardable;
		for (const FVerseFileDefinition& Definition : Contents.Definitions)
		{
			if (Definition.bForwardable)
			{
				Forwardable.Add(&Definition);
			}
		}

		FString Source;
		Source += FString::Printf(TEXT("# The definitions of this file moved to %s.\n"), *NewScopeVersePath);
		Source += TEXT("# Remove this file once nothing refers to the old location anymore.\n");

		if (Forwardable.IsEmpty())
		{
			return Source;
		}

		Source += TEXT("\n");
		const FVerseNameSet ReferencedScopes = GetReferencedScopes(Contents, Forwardable);
		const TArray<const FVerseFileUsing*> NeededUsings = GetNeededUsings(Contents, Forwardable, NewScopeVersePath, ReferencedScopes);
		for (const FVerseFileUsing* Using : NeededUsings)
		{
			Source += Using->Code + TEXT("\n");
		}
		if (!NeededUsings.IsEmpty())
		{
			Source += TEXT("\n");
		}

		Source += FString::Printf(TEXT("%s<internal> := module:\n"), *HelperModule);
		Source += FString::Printf(TEXT("%susing { %s }\n"), Indent, *NewScopeVersePath);
		for (const FString& HelperUsingPath : GetHelperUsingPaths(Contents.ScopeVersePath, NewScopeVersePath, ReferencedScopes, NeededUsings))
		{
			Source += FString::Printf(TEXT("%susing { %s }\n"), Indent, *HelperUsingPath);
		}
		for (const FVerseFileDefinition* Definition : Forwardable)
		{
			const FString Target = Definition->Name + TEXT("_forwarding_target");
			if (Definition->Kind == EVerseFileDefinitionKind::Type)
			{
				Source += FString::Printf(TEXT("%s%s<public> := %s%s\n"), Indent, *Target, *Qualifier, *Definition->Name);
			}
			else if (Definition->Kind == EVerseFileDefinitionKind::Constant)
			{
				Source += FString::Printf(TEXT("%s%s<public>:%s = %s%s\n"), Indent, *Target,
					*RetargetQualifiedTypes(Definition->QualifiedType, Contents, NewScopeVersePath), *Qualifier, *Definition->Name);
			}
			else if (Definition->Kind == EVerseFileDefinitionKind::Function)
			{
				TArray<FString> Parameters;
				for (const FVerseForwardingParameter& Parameter : Definition->Parameters)
				{
					Parameters.Add(FString::Printf(TEXT("%s%s:%s"), Parameter.bNamed ? TEXT("?") : TEXT(""), *Parameter.Name,
						*RetargetQualifiedTypes(Parameter.QualifiedType, Contents, NewScopeVersePath)));
				}
				Source += FString::Printf(TEXT("%s%s<public>(%s)%s:%s = %s%s%s\n"), Indent, *Target, *FString::Join(Parameters, TEXT(", ")),
					*Definition->EffectSpecifiers, *RetargetQualifiedTypes(Definition->QualifiedType, Contents, NewScopeVersePath),
					*Qualifier, *Definition->Name, *BuildArguments(*Definition));
			}
		}

		Source += TEXT("\n");
		for (const FVerseFileDefinition* Definition : Forwardable)
		{
			// Qualified with the old scope, a forwarding definition may share its name with its target when the
			// target moved to an enclosing module. Declarations that are already qualified are kept as authored.
			const FString Declaration = Definition->Declaration.StartsWith(TEXT("("))
				? Definition->Declaration
				: FString::Printf(TEXT("(%s:)%s"), *Contents.ScopeVersePath, *Definition->Declaration);
			const FString Target = FString::Printf(TEXT("%s.%s_forwarding_target"), *HelperModule, *Definition->Name);
			const TCHAR* Assignment = Definition->bInferred ? TEXT(":=") : TEXT("=");
			if (Definition->Kind == EVerseFileDefinitionKind::Type)
			{
				Source += FString::Printf(TEXT("%s := %s\n"), *Declaration, *Target);
			}
			else if (Definition->Kind == EVerseFileDefinitionKind::Constant)
			{
				Source += FString::Printf(TEXT("%s %s %s\n"), *Declaration, Assignment, *Target);
			}
			else if (Definition->Kind == EVerseFileDefinitionKind::Function)
			{
				Source += FString::Printf(TEXT("%s %s %s%s\n"), *Declaration, Assignment, *Target, *BuildArguments(*Definition));
			}
		}
		return Source;
	}
}

#undef LOCTEXT_NAMESPACE
