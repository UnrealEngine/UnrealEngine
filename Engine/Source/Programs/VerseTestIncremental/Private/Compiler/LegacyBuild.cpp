// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include <cmath>

struct FLegacyBuild::FImpl
{
	uLang::TSPtr<VerseLegacy::CProgramBuildManager> BuildManager;
	uLang::TSPtr<VerseLegacy::CSourceFileProject> Project;

	// Of the last build
	TArray<FGlitchRecord> Glitches;
};

FSemaFact MakeGlitchFact(const FGlitchRecord& Glitch)
{
	const auto LegacyGlitch = MakeGlitch(Glitch);
	const VerseLegacy::SGlitchResult& Result = LegacyGlitch->_Result;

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

static void AppendFloatBound(uLang::CUTF8StringBuilder& Text, double Value)
{
	if (std::isnan(Value))
	{
		Text.Append("nan");
	}
	else if (std::isinf(Value))
	{
		Text.Append(Value > 0.0 ? "inf" : "-inf");
	}
	else
	{
		Text.AppendFormat("%.17g", Value);
	}
}

struct FTypeDump
{
	TArray<const VerseLegacy::CFlowType*> VisitedFlowTypes;

	// A flow type is dumped as its child alone: the queries have the child where the legacy compiler has the flow type
	bool bFlowTypesAsChild = false;
};

// The structure of a type as stored, in the text DumpType of the queries prints the same type in
static void AppendTypeDump(uLang::CUTF8StringBuilder& Text, const VerseLegacy::CTypeBase* Type, FTypeDump& Dump)
{
	using namespace VerseLegacy;

	const auto AppendParts = [&Text, &Dump](const char* Open, const CTypeBase* First, const CTypeBase* Second = nullptr)
	{
		Text.Append(Open);
		AppendTypeDump(Text, First, Dump);
		if (Second != nullptr)
		{
			Text.Append(", ");
			AppendTypeDump(Text, Second, Dump);
		}
	};

	if (Type == nullptr)
	{
		Text.Append("null");
		return;
	}
	if (const CAliasType* AliasType = Type->AsAliasType())
	{
		Text.AppendFormat("Alias(%s, ", GetQualifiedNameString(AliasType->GetDefinition()).AsCString());
		AppendTypeDump(Text, AliasType->GetAliasedType(), Dump);
		Text.Append(")");
		return;
	}
	if (const CFlowType* FlowType = Type->AsFlowType())
	{
		if (Dump.VisitedFlowTypes.Contains(FlowType))
		{
			Text.Append("Flow(...)");
			return;
		}
		Dump.VisitedFlowTypes.Push(FlowType);
		if (Dump.bFlowTypesAsChild)
		{
			AppendTypeDump(Text, FlowType->GetChild(), Dump);
		}
		else
		{
			Text.Append(FlowType->Polarity() == ETypePolarity::Negative ? "Flow(negative, " : "Flow(positive, ");
			AppendTypeDump(Text, FlowType->GetChild(), Dump);
			Text.Append(")");
		}
		Dump.VisitedFlowTypes.Pop();
		return;
	}

	const CNormalType& NormalType = Type->GetNormalType();
	if (static_cast<const CTypeBase*>(&NormalType) != Type)
	{
		AppendParts("Instantiated(", &NormalType);
		Text.Append(")");
		return;
	}

	switch (NormalType.GetKind())
	{
	case VerseLegacy::ETypeKind::Int:
	{
		const CIntType& IntType = NormalType.AsChecked<CIntType>();
		Text.Append("Int(");
		if (IntType.GetMin().IsFinite())
		{
			Text.AppendFormat("%lld", static_cast<long long>(IntType.GetMin().GetFiniteInt()));
		}
		else
		{
			Text.Append("-inf");
		}
		Text.Append("..");
		if (IntType.GetMax().IsFinite())
		{
			Text.AppendFormat("%lld", static_cast<long long>(IntType.GetMax().GetFiniteInt()));
		}
		else
		{
			Text.Append("inf");
		}
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Float:
	{
		const CFloatType& FloatType = NormalType.AsChecked<CFloatType>();
		Text.Append("Float(");
		AppendFloatBound(Text, FloatType.GetMin());
		Text.Append("..");
		AppendFloatBound(Text, FloatType.GetMax());
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Type:
	{
		const CTypeType& TypeType = NormalType.AsChecked<CTypeType>();
		AppendParts("Type(", TypeType.NegativeType(), TypeType.PositiveType());
		Text.Append(TypeType.IsCastable() ? ", castable" : "");
		Text.Append(TypeType.IsConcrete() ? ", concrete" : "");
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Array:
		AppendParts("Array(", NormalType.AsChecked<CArrayType>().GetElementType());
		Text.Append(")");
		break;
	case VerseLegacy::ETypeKind::Generator:
		AppendParts("Generator(", NormalType.AsChecked<CGeneratorType>().GetElementType());
		Text.Append(")");
		break;
	case VerseLegacy::ETypeKind::Option:
		AppendParts("Option(", NormalType.AsChecked<COptionType>().GetValueType());
		Text.Append(")");
		break;
	case VerseLegacy::ETypeKind::Map:
	{
		const CMapType& MapType = NormalType.AsChecked<CMapType>();
		AppendParts("Map(", MapType.GetKeyType(), MapType.GetValueType());
		Text.Append(MapType.IsWeak() ? ", weak)" : ")");
		break;
	}
	case VerseLegacy::ETypeKind::Pointer:
	{
		const CPointerType& PointerType = NormalType.AsChecked<CPointerType>();
		AppendParts("Pointer(", PointerType.NegativeValueType(), PointerType.PositiveValueType());
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Reference:
	{
		const CReferenceType& ReferenceType = NormalType.AsChecked<CReferenceType>();
		AppendParts("Reference(", ReferenceType.NegativeValueType(), ReferenceType.PositiveValueType());
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Tuple:
	{
		const CTupleType& TupleType = NormalType.AsChecked<CTupleType>();
		Text.Append("Tuple(");
		for (int32 Index = 0; Index < TupleType.Num(); ++Index)
		{
			Text.Append(Index > 0 ? ", " : "");
			AppendTypeDump(Text, TupleType[Index], Dump);
		}
		if (TupleType.GetFirstNamedIndex() != TupleType.Num())
		{
			Text.AppendFormat(" named from %d", TupleType.GetFirstNamedIndex());
		}
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Named:
	{
		const CNamedType& NamedType = NormalType.AsChecked<CNamedType>();
		Text.AppendFormat("Named(%s, ", NamedType.GetName().AsCString());
		AppendTypeDump(Text, NamedType.GetValueType(), Dump);
		Text.Append(NamedType.HasValue() ? ", has value)" : ")");
		break;
	}
	case VerseLegacy::ETypeKind::Function:
	{
		const CFunctionType& FunctionType = NormalType.AsChecked<CFunctionType>();
		AppendParts("Function(", &FunctionType.GetParamsType(), &FunctionType.GetReturnType());
		Text.Append(", {");
		const char* Separator = "";
		const SEffectSet Effects = FunctionType.GetEffects();
#define VISIT_EFFECT(Name) \
		if (Effects[EEffect::Name]) \
		{ \
			Text.Append(Separator); \
			Text.Append(#Name); \
			Separator = "|"; \
		}
		VERSE_ENUM_EFFECTS(VISIT_EFFECT)
#undef VISIT_EFFECT
		Text.Append("}");
		Text.Append(FunctionType.IsClosed() ? ", closed" : "");
		if (FunctionType.GetTypeVariables().Num() > 0)
		{
			Separator = ", vars(";
			for (const CTypeVariable* Variable : FunctionType.GetTypeVariables())
			{
				Text.Append(Separator);
				Separator = "; ";
				Text.AppendFormat("%s: ", Variable->AsNameCString());
				AppendTypeDump(Text, Variable->GetNegativeType(), Dump);
				Text.Append(" .. ");
				AppendTypeDump(Text, Variable->GetPositiveType(), Dump);
				Text.Append(Variable->_ExplicitParam != nullptr ? " explicit" : "");
				if (Variable->_NegativeTypeVariable != nullptr)
				{
					Text.AppendFormat(" negative variable %s", Variable->_NegativeTypeVariable->AsNameCString());
				}
			}
			Text.Append(")");
		}
		Text.Append(FunctionType.ImplicitlySpecialized() ? ", implicitly specialized" : "");
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Variable:
		Text.AppendFormat("Variable(%s)", NormalType.AsChecked<CTypeVariable>().AsNameCString());
		break;
	case VerseLegacy::ETypeKind::Class:
	{
		const CClass& Class = NormalType.AsChecked<CClass>();
		const CClass& PositiveClass = Class.IsPositiveType() ? Class : *Class._Negative;
		Text.AppendFormat("Class(%s%s", Class.IsPositiveType() ? "" : "negative ", GetQualifiedNameString(*Class.Definition()).AsCString());
		if (PositiveClass._TypeVariableSubstitutions.Num() > 0)
		{
			const char* Separator = " [";
			// What a type variable is in an instance is a pair of flow types, dumped as their children: the queries have the children
			const ::TGuardValue<bool> FlowTypesAsChild(Dump.bFlowTypesAsChild, true);
			for (const STypeVariableSubstitution& Substitution : PositiveClass._TypeVariableSubstitutions)
			{
				// Not the second variable of an explicit type parameter: what flows into its flow types depends on bodies
				if (Substitution._TypeVariable->_ExplicitParam != nullptr && Substitution._TypeVariable->_NegativeTypeVariable == nullptr)
				{
					continue;
				}
				Text.Append(Separator);
				Separator = ", ";
				Text.AppendFormat("%s := ", Substitution._TypeVariable->AsNameCString());
				AppendTypeDump(Text, Substitution._NegativeType, Dump);
				Text.Append(" / ");
				AppendTypeDump(Text, Substitution._PositiveType, Dump);
			}
			Text.Append("]");
		}
		Text.Append(")");
		break;
	}
	case VerseLegacy::ETypeKind::Module:
	case VerseLegacy::ETypeKind::Enumeration:
	case VerseLegacy::ETypeKind::Union:
		Text.AppendFormat("%s(%s)", TypeKindAsCString(NormalType.GetKind()), GetQualifiedNameString(*NormalType.AsNominalType()->Definition()).AsCString());
		break;
	case VerseLegacy::ETypeKind::Unknown:
	case VerseLegacy::ETypeKind::False:
	case VerseLegacy::ETypeKind::True:
	case VerseLegacy::ETypeKind::Void:
	case VerseLegacy::ETypeKind::Any:
	case VerseLegacy::ETypeKind::Comparable:
	case VerseLegacy::ETypeKind::Logic:
	case VerseLegacy::ETypeKind::Rational:
	case VerseLegacy::ETypeKind::Char8:
	case VerseLegacy::ETypeKind::Char32:
	case VerseLegacy::ETypeKind::Path:
	case VerseLegacy::ETypeKind::Range:
	case VerseLegacy::ETypeKind::Persistable:
	case VerseLegacy::ETypeKind::Object:
		Text.Append(TypeKindAsCString(NormalType.GetKind()));
		break;
	}
}

static uLang::CUTF8String DumpType(const VerseLegacy::CTypeBase* Type, bool bFlowTypesAsChild = false)
{
	uLang::CUTF8StringBuilder Text;
	FTypeDump Dump;
	Dump.bFlowTypesAsChild = bFlowTypesAsChild;
	AppendTypeDump(Text, Type, Dump);
	return Text.MoveToString();
}

// A data definition that has a type, and where its facts are
struct FTypedDataDefinition
{
	const VerseLegacy::CDataDefinition* DataMember = nullptr;
	FSemaFact Position;
};

// For each typed data definition, the first one in fact order that has the same type object
static void ListTypeIdentityFacts(TArray<FTypedDataDefinition>& TypedDefinitions, TArray<FSemaFact>& OutFacts)
{
	TypedDefinitions.StableSort([](const FTypedDataDefinition& A, const FTypedDataDefinition& B)
	{
		if (A.Position.Path != B.Position.Path)
		{
			return A.Position.Path < B.Position.Path;
		}
		if (A.Position.Row != B.Position.Row)
		{
			return A.Position.Row < B.Position.Row;
		}
		return A.Position.Column < B.Position.Column;
	});

	for (const FTypedDataDefinition& Typed : TypedDefinitions)
	{
		const VerseLegacy::CDataDefinition* FirstPositive = nullptr;
		const VerseLegacy::CDataDefinition* FirstNegative = nullptr;
		for (const FTypedDataDefinition& Other : TypedDefinitions)
		{
			check(Other.DataMember != nullptr);
			if (FirstPositive == nullptr && Other.DataMember->GetType() == Typed.DataMember->GetType())
			{
				FirstPositive = Other.DataMember;
			}
			if (FirstNegative == nullptr && Other.DataMember->_NegativeType == Typed.DataMember->_NegativeType)
			{
				FirstNegative = Other.DataMember;
			}
		}

		// Typed is one of them
		check(FirstPositive != nullptr && FirstNegative != nullptr);

		FSemaFact& Fact = OutFacts.Add_GetRef(Typed.Position);
		Fact.Text = uLang::CUTF8String("type identity %s  negative %s",
			VerseLegacy::GetQualifiedNameString(*FirstPositive).AsCString(), VerseLegacy::GetQualifiedNameString(*FirstNegative).AsCString());
	}
}

// The facts of one data definition, each in the text `sema` prints the same fact in
static void ListDataDefinitionFacts(const VerseLegacy::CSemanticProgram& Program, const uLang::CUTF8String& Path, const VerseLegacy::CExprDataDefinition& Definition, TArray<FSemaFact>& OutFacts, TArray<FTypedDataDefinition>& OutTypedDefinitions)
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

		uLang::CUTF8StringBuilder Structure;
		Structure.Append("type structure ");
		Structure.Append(DumpType(DataMember.GetType()));
		Structure.Append("  negative ");
		Structure.Append(DumpType(DataMember._NegativeType));
		AddFact(Definition, Structure.MoveToString());

		FTypedDataDefinition& Typed = OutTypedDefinitions.AddDefaulted_GetRef();
		Typed.DataMember = &DataMember;
		Typed.Position = OutFacts.Last();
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

// The facts of one function definition: its signature as stored, and each parameter's data definition.
// A flow type in them is dumped as its child, which is what the queries store for the bound of a type variable of a `where`.
static void ListFunctionDefinitionFacts(const uLang::CUTF8String& Path, const VerseLegacy::CExprFunctionDefinition& Definition, TArray<FSemaFact>& OutFacts)
{
	const VerseLegacy::CFunction& Function = *Definition._Function;

	FSemaFact Position;
	Position.Path = Path;
	if (const VerseLegacy::Verse::Vst::Node* VstNode = Definition.GetMappedVstNode())
	{
		Position.Row = VstNode->Whence().BeginRow() + 1;
		Position.Column = VstNode->Whence().BeginColumn() + 1;
	}
	const auto AddFact = [&Position, &OutFacts](uLang::CUTF8String Text)
	{
		OutFacts.Add_GetRef(Position).Text = MoveTemp(Text);
	};
	const auto AppendBoth = [](uLang::CUTF8StringBuilder& Text, const VerseLegacy::CTypeBase* PositiveType, const VerseLegacy::CTypeBase* NegativeType)
	{
		Text.Append(DumpType(PositiveType, true));
		Text.Append("  negative ");
		Text.Append(DumpType(NegativeType, true));
	};

	AddFact(uLang::CUTF8String("function  %s", Function.AsNameCString()));
	AddFact(uLang::CUTF8String("qualified %s", VerseLegacy::GetQualifiedNameString(Function).AsCString()));

	const VerseLegacy::CFunctionType* PositiveType = Function._Signature.GetFunctionType();
	const VerseLegacy::CFunctionType* NegativeType = Function._NegativeType;
	AddFact(uLang::CUTF8String("signature %s  negative %s",
		PositiveType != nullptr ? PositiveType->AsCode().AsCString() : "null",
		NegativeType != nullptr ? NegativeType->AsCode().AsCString() : "null"));

	uLang::CUTF8StringBuilder Structure;
	Structure.Append("signature structure ");
	AppendBoth(Structure, PositiveType, NegativeType);
	AddFact(Structure.MoveToString());

	for (const VerseLegacy::CDataDefinition* Param : Function._Signature.GetParams())
	{
		uLang::CUTF8StringBuilder Text;
		Text.AppendFormat("param %s  type structure ", Param->AsNameCString());
		AppendBoth(Text, Param->GetType(), Param->_NegativeType);
		Text.Append(Param->_bNamed ? "  named" : "");
		// Legacy has no flag for the default: it is the value of the parameter's definition node
		Text.Append(Param->GetAstNode() != nullptr && Param->GetAstNode()->Value() ? "  has default" : "");
		if (Param->_ImplicitParam != nullptr)
		{
			Text.AppendFormat("  type variable %s", Param->_ImplicitParam->AsNameCString());
		}
		AddFact(Text.MoveToString());
	}

	if (Function._ExtensionFieldAccessorKind == VerseLegacy::EExtensionFieldAccessorKind::ExtensionMethod)
	{
		AddFact("extension method");
	}
	else if (Function._ExtensionFieldAccessorKind == VerseLegacy::EExtensionFieldAccessorKind::ExtensionDataMember)
	{
		AddFact("extension data member");
	}
	if (Function.IsConstructor())
	{
		AddFact("constructor");
	}
	if (Function._bIsParametricTypeScope)
	{
		AddFact("parametric type");
	}
}

// The top-level members of the snippets under Members: of a package, or of a directory module of one. OutSnippetPaths gets the path of each snippet.
static void ListMemberFacts(const VerseLegacy::CSemanticProgram& Program, const VerseLegacy::CMemberDefinitions& Members, TArray<FSemaFact>& OutFacts, TArray<uLang::CUTF8String>& OutSnippetPaths, TArray<FTypedDataDefinition>& OutTypedDefinitions)
{
	for (const uLang::TSRef<VerseLegacy::CExpressionBase>& Member : Members.Members())
	{
		if (Member->GetNodeType() == VerseLegacy::EAstNodeType::Definition_Module)
		{
			ListMemberFacts(Program, static_cast<const VerseLegacy::CExprModuleDefinition&>(*Member), OutFacts, OutSnippetPaths, OutTypedDefinitions);
		}
		else if (Member->GetNodeType() == VerseLegacy::EAstNodeType::Context_Snippet)
		{
			const VerseLegacy::CExprSnippet& Snippet = static_cast<const VerseLegacy::CExprSnippet&>(*Member);
			OutSnippetPaths.Add(Snippet._Path);
			for (const uLang::TSRef<VerseLegacy::CExpressionBase>& SnippetMember : Snippet.Members())
			{
				if (SnippetMember->GetNodeType() == VerseLegacy::EAstNodeType::Definition_Data)
				{
					ListDataDefinitionFacts(Program, Snippet._Path, static_cast<const VerseLegacy::CExprDataDefinition&>(*SnippetMember), OutFacts, OutTypedDefinitions);
				}
				else if (SnippetMember->GetNodeType() == VerseLegacy::EAstNodeType::Definition_Function)
				{
					ListFunctionDefinitionFacts(Snippet._Path, static_cast<const VerseLegacy::CExprFunctionDefinition&>(*SnippetMember), OutFacts);
				}
			}
		}
	}
}

// The attributes of a built-in definition, in order: "intrinsic, @available{4200}". One that is no specifier has the `@`.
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
		Text.Append(Attribute._Type == VerseLegacy::SAttribute::EType::Attribute ? "@" : "");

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

			uLang::CUTF8StringBuilder Structure;
			Structure.Append("signature structure ");
			Structure.Append(DumpType(&FunctionType));
			for (const VerseLegacy::CDataDefinition* Param : Function->_Signature.GetParams())
			{
				Structure.AppendFormat("  param %s:", Param->AsNameCString());
				Structure.Append(DumpType(Param->GetType()));
			}
			AddFact(Definition, Structure.MoveToString());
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
				AddFact(Definition, uLang::CUTF8String("type structure %s", DumpType(TypeAlias->GetType()).AsCString()));
			}
		}
		else if (const VerseLegacy::CDataDefinition* Data = Definition.AsNullable<VerseLegacy::CDataDefinition>())
		{
			if (Data->GetType() != nullptr)
			{
				AddFact(Definition, uLang::CUTF8String("type %s", Data->GetType()->AsCode().AsCString()));
				AddFact(Definition, uLang::CUTF8String("type structure %s  negative %s", DumpType(Data->GetType()).AsCString(), DumpType(Data->_NegativeType).AsCString()));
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
					AddFact(Definition, uLang::CUTF8String("member %s  type structure %s  negative %s", DataMember->AsNameCString(),
						DumpType(DataMember->GetType()).AsCString(), DumpType(DataMember->_NegativeType).AsCString()));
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
	TArray<FTypedDataDefinition> TypedDefinitions;
	ListMemberFacts(Program, *Package, OutFacts, SnippetPaths, TypedDefinitions);
	ListTypeIdentityFacts(TypedDefinitions, OutFacts);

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
