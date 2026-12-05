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
#include "Compiler/Legacy/Semantics/DataDefinition.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticTypes.h"
#include "Compiler/Legacy/SourceProject/SourceFileProject.h"
#include "Compiler/Legacy/SourceProject/SourceProject.h"
#include "Compiler/Legacy/Semantics/TypeAlias.h"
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

	for (const FGlitchRecord& Glitch : Impl->Glitches)
	{
		if (SnippetPaths.Contains(Glitch.SnippetPath))
		{
			OutFacts.Add(MakeGlitchFact(Glitch));
		}
	}
	return true;
}
