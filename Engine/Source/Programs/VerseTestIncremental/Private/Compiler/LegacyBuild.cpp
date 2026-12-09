// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/LegacyBuild.h"

#include "Compiler/GlitchRecord.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/HostServices/FileSystem.h"
#include "Compiler/Legacy/Parser/ParserPass.h"
#include "Compiler/Legacy/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "Compiler/Legacy/Semantics/AccessLevel.h"
#include "Compiler/Legacy/Semantics/AstPrinter.h"
#include "Compiler/Legacy/Semantics/Attributable.h"
#include "Compiler/Legacy/Semantics/AvailableAttributeUtils.h"
#include "Compiler/Legacy/Semantics/DataDefinition.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticClass.h"
#include "Compiler/Legacy/Semantics/SemanticFunction.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"
#include "Compiler/Legacy/Semantics/SemanticTypes.h"
#include "Compiler/Legacy/SourceProject/SourceFileProject.h"
#include "Compiler/Legacy/SourceProject/SourceProject.h"
#include "Compiler/Legacy/Semantics/TypeAlias.h"
#include "Compiler/Legacy/Semantics/TypeVariable.h"
#include "Compiler/Legacy/Syntax/VstNode.h"
#include "Compiler/Legacy/Toolchain/ProgramBuildManager.h"

#include <cinttypes>

struct FLegacyBuild::FImpl
{
	uLang::TSPtr<VerseLegacy::CProgramBuildManager> BuildManager;
	uLang::TSPtr<VerseLegacy::CSourceFileProject> Project;

	// Of the last build
	TArray<FGlitchRecord> Glitches;
};

FSemaFact MakeGlitchFact(const FGlitchRecord& Glitch)
{
	const VerseLegacy::SGlitchResult& Result = MakeGlitch(Glitch)->_Result;

	FSemaFact Fact;
	Fact.Path = Glitch.SnippetPath;
	Fact.Row = static_cast<int32>(Glitch.BeginRow) + 1;
	Fact.Column = static_cast<int32>(Glitch.BeginColumn) + 1;
	Fact.Text = uLang::CUTF8String("glitch %u to %u:%u  %s",
		VerseLegacy::GetDiagnosticInfo(Result._Id).ReferenceCode, Glitch.EndRow + 1, Glitch.EndColumn + 1, Result._Message.AsCString());
	return Fact;
}

FLegacyBuild::FLegacyBuild()
	: Impl(MakeUnique<FImpl>())
{
}

FLegacyBuild::~FLegacyBuild() = default;

FBuildRecord FLegacyBuild::Build(const uLang::CUTF8String& ProjectPath, const FBuildSettings& Settings)
{
	checkf(Settings.bTargetVerseVM, TEXT("Targeting the BPVM is unsupported. The Legacy copy is compiled for the Verse VM only."));

	Reset();

	FBuildRecord Record;
	const uLang::TSRef<VerseLegacy::CDiagnostics> Diagnostics = uLang::TSRef<VerseLegacy::CDiagnostics>::New();
	const uLang::TSRef<VerseLegacy::CSourceFileProject> Project = uLang::TSRef<VerseLegacy::CSourceFileProject>::New(
		ProjectPath, uLang::TSRef<VerseLegacy::CFileSystem>::New(), Diagnostics);
	Record.NumPackages = Project->_Packages.Num();
	Record.NumSnippets = Project->GetNumSnippets();

	bool bCompiled = false;
	if (!Diagnostics->HasErrors())
	{
		// Front end only: a parser and a semantic analyzer, and no assembler.
		VerseLegacy::SBuildManagerParams ManagerParams;
		ManagerParams._ToolchainOverrides.Parser = uLang::TSPtr<VerseLegacy::IParserPass>(uLang::TSPtr<VerseLegacy::CParserPass>::New());
		ManagerParams._ToolchainOverrides.SemanticAnalyzer = uLang::TSPtr<VerseLegacy::ISemanticAnalyzerPass>(uLang::TSPtr<VerseLegacy::CSemanticAnalyzerPass>::New());
		const uLang::TSRef<VerseLegacy::CProgramBuildManager> BuildManager = uLang::TSRef<VerseLegacy::CProgramBuildManager>::New(ManagerParams);

		VerseLegacy::SBuildContext BuildContext(Diagnostics);
		BuildContext._Params._bSemanticAnalysisOnly = true;
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = false;
		BuildContext._Params._LinkType = VerseLegacy::SBuildParams::ELinkParam::Skip;
		BuildContext._Params._TargetVM = VerseLegacy::SBuildParams::EWhichVM::VerseVM;
		BuildContext._Params._bUObjectLeniency = Settings.bUObjectLeniency;
		BuildContext._Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;
		BuildContext._Params._UploadedAtFNVersion = Settings.UploadedAtFNVersion;
		BuildContext._Params._Dialect = Settings.Dialect;

		BuildManager->SetSourceProject(Project);
		bCompiled = !BuildManager->BuildProject(*Project, BuildContext).HasFailure();

		Impl->BuildManager = BuildManager;
		Impl->Project = Project;
	}

	Record.NumErrors = Diagnostics->GetErrorNum();
	Record.NumWarnings = Diagnostics->GetWarningNum();
	Record.bSucceeded = bCompiled && Record.NumErrors == 0;
	for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Record.Glitches.Add(MakeGlitchRecord(*Glitch));
	}
	Impl->Glitches = Record.Glitches;
	return Record;
}

void FLegacyBuild::Reset()
{
	Impl->BuildManager.Reset();
	Impl->Project.Reset();
	Impl->Glitches.Empty();
}

bool FLegacyBuild::HasProgram() const
{
	return Impl->BuildManager && Impl->BuildManager->GetProgramContext()._Program->_AstProject;
}

TArray<uLang::CUTF8String> FLegacyBuild::GetPackageNames() const
{
	TArray<uLang::CUTF8String> Names;
	if (Impl->Project)
	{
		for (const VerseLegacy::CSourceProject::SPackage& Package : Impl->Project->_Packages)
		{
			Names.Add(Package._Package->GetName());
		}
	}
	return Names;
}

bool FLegacyBuild::PrintAst(const uLang::CUTF8String& PackageName, uLang::CUTF8String& OutText) const
{
	if (!HasProgram())
	{
		return false;
	}

	const VerseLegacy::CSemanticProgram& Program = *Impl->BuildManager->GetProgramContext()._Program;
	const VerseLegacy::CAstPackage* Package = Program._AstProject->FindPackageByName(PackageName);
	if (Package == nullptr)
	{
		return false;
	}

	OutText = VerseLegacy::PrintAst(Program, *Package);
	return true;
}

// The facts of one data definition, each in the text `sema` prints the same fact in
static void ListDataDefinitionFacts(const VerseLegacy::CSemanticProgram& Program, const uLang::CUTF8String& Path, const VerseLegacy::CExprDataDefinition& Definition, TArray<FSemaFact>& OutFacts)
{
	const auto AddFact = [&Path, &OutFacts](const VerseLegacy::CExpressionBase& Node, uLang::CUTF8String Text)
	{
		FSemaFact& Fact = OutFacts.AddDefaulted_GetRef();
		Fact.Path = Path;
		if (const VerseLegacy::Verse::Vst::Node* VstNode = Node.GetMappedVstNode())
		{
			Fact.Row = VstNode->Whence().BeginRow() + 1;
			Fact.Column = VstNode->Whence().BeginColumn() + 1;
		}
		Fact.Text = MoveTemp(Text);
	};

	const VerseLegacy::CDataDefinition& DataMember = *Definition._DataMember;

	AddFact(Definition, uLang::CUTF8String("%s%sdata  %s", DataMember.IsVar() ? "var " : "", DataMember.IsLive() ? "live " : "", DataMember.AsNameCString()));
	AddFact(Definition, uLang::CUTF8String("qualified %s", VerseLegacy::GetQualifiedNameString(DataMember).AsCString()));

	if (DataMember.GetType() != nullptr && DataMember._NegativeType != nullptr)
	{
		AddFact(Definition, uLang::CUTF8String("type %s  negative %s", DataMember.GetType()->AsCode().AsCString(), DataMember._NegativeType->AsCode().AsCString()));
	}

	if (const VerseLegacy::CExpressionBase* ValueDomain = Definition.ValueDomain().Get())
	{
		uLang::CUTF8String Alias;
		if (ValueDomain->GetNodeType() == VerseLegacy::EAstNodeType::Identifier_TypeAlias)
		{
			const VerseLegacy::CTypeAlias& TypeAlias = static_cast<const VerseLegacy::CExprIdentifierTypeAlias&>(*ValueDomain)._TypeAlias;
			Alias = uLang::CUTF8String("  alias %s", VerseLegacy::GetQualifiedNameString(TypeAlias).AsCString());
		}

		const VerseLegacy::CTypeBase* ResultType = ValueDomain->GetResultType(Program);
		const VerseLegacy::CTypeType* TypeType = ResultType != nullptr ? ResultType->GetNormalType().AsNullable<VerseLegacy::CTypeType>() : nullptr;
		if (TypeType != nullptr)
		{
			AddFact(*ValueDomain, uLang::CUTF8String("value domain: %s  negative %s%s", TypeType->PositiveType()->AsCode().AsCString(), TypeType->NegativeType()->AsCode().AsCString(), Alias.AsCString()));
		}
		else
		{
			AddFact(*ValueDomain, uLang::CUTF8String("value domain: not a type%s", Alias.AsCString()));
		}
	}

	AddFact(Definition, uLang::CUTF8String("access %s%s",
		VerseLegacy::SAccessLevel::KindAsCString(DataMember.DerivedAccessLevel()._Kind),
		DataMember.SelfAccessLevel().IsSet() ? "" : "  default"));

	// The value is inside the CExprInvokeType that applies the definition's type to it
	const VerseLegacy::CExpressionBase* Value = Definition.Value().Get();
	if (Value != nullptr && Value->GetNodeType() == VerseLegacy::EAstNodeType::Invoke_Type)
	{
		Value = static_cast<const VerseLegacy::CExprInvokeType&>(*Value)._Argument.Get();
	}
	if (Value != nullptr && Value->GetNodeType() == VerseLegacy::EAstNodeType::Literal_Number)
	{
		const VerseLegacy::CExprNumber& Number = static_cast<const VerseLegacy::CExprNumber&>(*Value);
		const uLang::CUTF8String Type = Number.GetResultType(Program)->AsCode();
		AddFact(Number, Number.IsFloat()
			? uLang::CUTF8String("number %.17g  type %s", Number.GetFloatValue(), Type.AsCString())
			: uLang::CUTF8String("number %" PRId64 "  type %s", Number.GetIntValue(), Type.AsCString()));
	}
	else if (Value != nullptr && Value->GetNodeType() == VerseLegacy::EAstNodeType::Error_)
	{
		AddFact(*Value, "value: error");
	}
}

// The top-level members of the snippets under Members: of a package, or of a directory module of one. OutSnippetPaths gets the path of each snippet.
static void ListMemberFacts(const VerseLegacy::CSemanticProgram& Program, const VerseLegacy::CMemberDefinitions& Members, TArray<FSemaFact>& OutFacts, TArray<uLang::CUTF8String>& OutSnippetPaths)
{
	for (const uLang::TSRef<VerseLegacy::CExpressionBase>& Member : Members.Members())
	{
		if (Member->GetNodeType() == VerseLegacy::EAstNodeType::Definition_Module)
		{
			ListMemberFacts(Program, static_cast<const VerseLegacy::CExprModuleDefinition&>(*Member), OutFacts, OutSnippetPaths);
		}
		else if (Member->GetNodeType() == VerseLegacy::EAstNodeType::Context_Snippet)
		{
			const VerseLegacy::CExprSnippet& Snippet = static_cast<const VerseLegacy::CExprSnippet&>(*Member);
			OutSnippetPaths.Add(Snippet._Path);
			for (const uLang::TSRef<VerseLegacy::CExpressionBase>& SnippetMember : Snippet.Members())
			{
				if (SnippetMember->GetNodeType() == VerseLegacy::EAstNodeType::Definition_Data)
				{
					ListDataDefinitionFacts(Program, Snippet._Path, static_cast<const VerseLegacy::CExprDataDefinition&>(*SnippetMember), OutFacts);
				}
			}
		}
	}
}

// The attributes of a built-in definition, in order: "intrinsic, available{4200}"
static uLang::CUTF8String ListBuiltInAttributes(const VerseLegacy::CSemanticProgram& Program, const VerseLegacy::CAttributable& Attributable)
{
	uLang::CUTF8StringBuilder Text;
	bool bFirst = true;
	for (const VerseLegacy::SAttribute& Attribute : Attributable._Attributes)
	{
		if (!bFirst)
		{
			Text.Append(", ");
		}
		bFirst = false;

		const VerseLegacy::CExpressionBase& Expression = *Attribute._Expression;
		if (Expression.GetNodeType() == VerseLegacy::EAstNodeType::Identifier_Class)
		{
			Text.Append(static_cast<const VerseLegacy::CExprIdentifierClass&>(Expression).GetClass(Program)->AsNameCString());
		}
		else if (const auto Version = VerseLegacy::GetAvailableAttributeVersion(Attribute, Program))
		{
			Text.Append(uLang::CUTF8String("available{%" PRIu64 "}", static_cast<uint64>(*Version)));
		}
		else
		{
			Text.Append("?");
		}
	}
	return Text.MoveToString();
}

// What PopulateCoreAPI made in Module and the modules under it, for each module Package has a part of.
// A fact has the module's Verse path as its path and no position.
static void ListBuiltInFacts(const VerseLegacy::CSemanticProgram& Program, const VerseLegacy::CModule& Module, const VerseLegacy::CAstPackage& Package, TArray<FSemaFact>& OutFacts)
{
	bool bInPackage = false;
	for (const VerseLegacy::CModulePart* Part : Module.GetParts())
	{
		bInPackage = bInPackage || Part->GetAstPackage() == &Package;
	}

	const uLang::CUTF8String Path = Module.GetScopePath('/', VerseLegacy::CScope::EPathMode::PrefixSeparator);
	const auto AddFact = [&Path, &OutFacts](const VerseLegacy::CDefinition& Definition, const uLang::CUTF8String& Text)
	{
		FSemaFact& Fact = OutFacts.AddDefaulted_GetRef();
		Fact.Path = Path;
		Fact.Text = uLang::CUTF8String("built-in %s  %s", VerseLegacy::GetQualifiedNameString(Definition).AsCString(), Text.AsCString());
	};
	const auto IsListed = [](const VerseLegacy::CDefinition& Definition)
	{
		return Definition.IsBuiltIn() && !Definition.IsA<VerseLegacy::CModule>();
	};

	const auto& Definitions = Module.GetDefinitions();
	for (int32 Index = 0; Index < Definitions.Num(); ++Index)
	{
		const VerseLegacy::CDefinition& Definition = *Definitions[Index];
		if (const VerseLegacy::CModule* Submodule = Definition.AsNullable<VerseLegacy::CModule>())
		{
			ListBuiltInFacts(Program, *Submodule, Package, OutFacts);
		}
		if (!bInPackage || !IsListed(Definition))
		{
			continue;
		}

		// One line for the name: its kind, and how many definitions it has if more than one
		int32 NumBefore = 0;
		int32 NumDefinitions = 0;
		for (int32 OtherIndex = 0; OtherIndex < Definitions.Num(); ++OtherIndex)
		{
			const VerseLegacy::CDefinition& Other = *Definitions[OtherIndex];
			if (IsListed(Other) && Other.GetName() == Definition.GetName())
			{
				++NumDefinitions;
				NumBefore += OtherIndex < Index ? 1 : 0;
			}
		}
		if (NumBefore == 0)
		{
			const char* Kind = VerseLegacy::DefinitionKindAsCString(Definition.GetKind());
			AddFact(Definition, NumDefinitions > 1 ? uLang::CUTF8String("%s x%d", Kind, NumDefinitions) : uLang::CUTF8String(Kind));
		}

		const char* Access = VerseLegacy::SAccessLevel::KindAsCString(Definition.DerivedAccessLevel()._Kind);
		const uLang::CUTF8String Attributes = ListBuiltInAttributes(Program, Definition.GetAttributes());

		if (const VerseLegacy::CFunction* Function = Definition.AsNullable<VerseLegacy::CFunction>())
		{
			// A name can have several functions, so one line has all of a function
			const VerseLegacy::CFunctionType& FunctionType = *Function->_Signature.GetFunctionType();
			uLang::CUTF8StringBuilder Text;
			Text.Append(uLang::CUTF8String("signature %s", FunctionType.AsCode().AsCString()));

			// AsCode leaves out the names of the parameters, the negative type of a reference and the type of a type variable
			const auto AsCodeWithReference = [](const VerseLegacy::CTypeBase& Type)
			{
				const VerseLegacy::CReferenceType* Reference = Type.GetNormalType().AsNullable<VerseLegacy::CReferenceType>();
				return Reference == nullptr ? Type.AsCode()
					: uLang::CUTF8String("ref(%s, %s)", Reference->NegativeValueType()->AsCode().AsCString(), Reference->PositiveValueType()->AsCode().AsCString());
			};
			const char* Separator = "  params ";
			for (const VerseLegacy::CDataDefinition* Param : Function->_Signature.GetParams())
			{
				Text.Append(uLang::CUTF8String("%s%s:%s", Separator, Param->AsNameCString(), AsCodeWithReference(*Param->GetType()).AsCString()));
				Separator = ", ";
			}
			if (FunctionType.GetReturnType().GetNormalType().IsA<VerseLegacy::CReferenceType>())
			{
				Text.Append(uLang::CUTF8String("  returns %s", AsCodeWithReference(FunctionType.GetReturnType()).AsCString()));
			}
			Separator = "  where ";
			for (const VerseLegacy::CTypeVariable* Variable : FunctionType.GetTypeVariables())
			{
				Text.Append(uLang::CUTF8String("%s%s:%s", Separator, Variable->AsNameCString(), Variable->GetPositiveType()->AsCode().AsCString()));
				if (Variable->GetNegativeType() != Variable->GetPositiveType())
				{
					Text.Append(uLang::CUTF8String(" negative %s", Variable->GetNegativeType()->AsCode().AsCString()));
				}
				Separator = ", ";
			}
			if (FunctionType.ImplicitlySpecialized())
			{
				Text.Append("  implicitly specialized");
			}

			Text.Append(uLang::CUTF8String("  access %s", Access));
			if (!Attributes.IsEmpty())
			{
				Text.Append(uLang::CUTF8String("  attributes %s", Attributes.AsCString()));
			}
			if (Function->_ExtensionFieldAccessorKind == VerseLegacy::EExtensionFieldAccessorKind::ExtensionMethod)
			{
				Text.Append("  extension method");
			}
			else if (Function->_ExtensionFieldAccessorKind == VerseLegacy::EExtensionFieldAccessorKind::ExtensionDataMember)
			{
				Text.Append("  extension data member");
			}
			AddFact(Definition, Text.MoveToString());
			continue;
		}

		AddFact(Definition, uLang::CUTF8String("access %s", Access));
		if (!Attributes.IsEmpty())
		{
			AddFact(Definition, uLang::CUTF8String("attributes %s", Attributes.AsCString()));
		}

		if (const VerseLegacy::CTypeAlias* TypeAlias = Definition.AsNullable<VerseLegacy::CTypeAlias>())
		{
			if (TypeAlias->GetType() != nullptr)
			{
				AddFact(Definition, uLang::CUTF8String("type %s", TypeAlias->GetPositiveAliasedType()->AsCode().AsCString()));
			}
		}
		else if (const VerseLegacy::CDataDefinition* Data = Definition.AsNullable<VerseLegacy::CDataDefinition>())
		{
			if (Data->GetType() != nullptr)
			{
				AddFact(Definition, uLang::CUTF8String("type %s", Data->GetType()->AsCode().AsCString()));
			}
		}
		else if (const VerseLegacy::CClass* Class = Definition.AsNullable<VerseLegacy::CClass>())
		{
			if (Class->_Superclass != nullptr)
			{
				AddFact(Definition, uLang::CUTF8String("super %s", Class->_Superclass->AsNameCString()));
			}
			for (const auto& Member : Class->GetDefinitions())
			{
				if (const VerseLegacy::CDataDefinition* DataMember = Member->AsNullable<VerseLegacy::CDataDefinition>())
				{
					AddFact(Definition, uLang::CUTF8String("member %s:%s%s", DataMember->AsNameCString(),
						DataMember->GetType() != nullptr ? DataMember->GetType()->AsCode().AsCString() : "?", DataMember->HasInitializer() ? "  has default" : ""));
				}
			}
		}
	}
}

bool FLegacyBuild::ListFacts(const uLang::CUTF8String& PackageName, TArray<FSemaFact>& OutFacts) const
{
	if (!HasProgram())
	{
		return false;
	}

	const VerseLegacy::CSemanticProgram& Program = *Impl->BuildManager->GetProgramContext()._Program;
	const VerseLegacy::CAstPackage* Package = Program._AstProject->FindPackageByName(PackageName);
	if (Package == nullptr)
	{
		return false;
	}

	TArray<uLang::CUTF8String> SnippetPaths;
	ListMemberFacts(Program, *Package, OutFacts, SnippetPaths);

	if (Program._BuiltInPackage && Program._BuiltInPackage->_RootModule != nullptr)
	{
		ListBuiltInFacts(Program, *Program._BuiltInPackage->_RootModule->GetModule(), *Package, OutFacts);
	}

	for (const FGlitchRecord& Glitch : Impl->Glitches)
	{
		if (SnippetPaths.Contains(Glitch.SnippetPath))
		{
			OutFacts.Add(MakeGlitchFact(Glitch));
		}
	}
	return true;
}
