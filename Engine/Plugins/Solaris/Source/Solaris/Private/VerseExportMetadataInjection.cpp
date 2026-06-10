// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseExportMetadataInjection.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SolarisCVars.h"
#include "VerseExportMetadataLogging.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/CompilerPasses/SemanticAnalyzerPassUtils.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Semantics/TypeAlias.h"
#include "uLang/Syntax/VstNode.h"

DEFINE_LOG_CATEGORY(LogVerseExportMetadata);

namespace
{
	AUTORTFM_DISABLE uLang::CSymbol GetFieldName(const uLang::CExprDefinition& Def)
	{
		using namespace uLang;
		const TSPtr<CExpressionBase>& Element = Def.Element();
		if (TSPtr<CExprIdentifierData> IdData = AsNullable<CExprIdentifierData>(Element))
		{
			return IdData->GetName();
		}
		if (TSPtr<CExprIdentifierUnresolved> IdUnresolved = AsNullable<CExprIdentifierUnresolved>(Element))
		{
			return IdUnresolved->_Symbol;
		}
		return uLang::CSymbol();
	}

	// Returns the field's string literal value, or empty TOptional if the RHS is not
	// a string literal. Distinguishes "not a string literal" (empty TOptional) from
	// "empty string literal" (set TOptional with empty value -- valid for Value).
	// The value may be wrapped in CExprInvokeType when the field type is a coercion target.
	AUTORTFM_DISABLE uLang::TOptional<uLang::CUTF8String> GetStringFieldValue(const uLang::CExprDefinition& Def)
	{
		using namespace uLang;
		TSPtr<CExpressionBase> ValueExpr = Def.Value();
		if (TSPtr<CExprInvokeType> InvokeType = AsNullable<CExprInvokeType>(ValueExpr))
		{
			ValueExpr = InvokeType->_Argument;
		}
		if (TSPtr<CExprString> StrExpr = AsNullable<CExprString>(ValueExpr))
		{
			return StrExpr->_String;
		}
		return {};
	}
}

FVerseExportMetadataVisitor::FVerseExportMetadataVisitor(
	const uLang::TSRef<uLang::CSemanticProgram>& InProgram,
	uLang::CDiagnostics& InDiagnostics,
	const uLang::CClass* InExportMetadataClass)
	: _Program(InProgram)
	, _Diagnostics(InDiagnostics)
	, _ExportMetadataClass(InExportMetadataClass)
{
}

void FVerseExportMetadataVisitor::VisitElement(uLang::CAstNode& AstNode)
{
	using namespace uLang;

	const uint32 Hash = GetTypeHash(&AstNode);
	if (_VisitedNodes.ContainsByHash(Hash, &AstNode))
	{
		return;
	}
	_VisitedNodes.AddByHash(Hash, &AstNode);
	++NodesVisited;

	// Covers existing definition types where @export_metadata is supported.
	const EAstNodeType NodeType = AstNode.GetNodeType();
	switch (NodeType)
	{
	case EAstNodeType::Identifier_Class:
	{
		const CExprIdentifierClass& ClassId = static_cast<const CExprIdentifierClass&>(AstNode);
		// Interfaces are modeled as CClass with _ClassKind == EClassKind::Interface,
		// so this case covers interface references too -- no separate Identifier_Interface.
		if (const CClass* Class = ClassId.GetClass(*_Program); Class && Class->_Generalized)
		{
			CheckDefinitionForExportMetadata(*Class->_Generalized, AstNode);
		}
		break;
	}
	case EAstNodeType::Identifier_Data:
	{
		const CExprIdentifierData& DataId = static_cast<const CExprIdentifierData&>(AstNode);
		CheckDefinitionForExportMetadata(DataId._DataDefinition, AstNode);
		break;
	}
	case EAstNodeType::Identifier_Function:
	{
		const CExprIdentifierFunction& FuncId = static_cast<const CExprIdentifierFunction&>(AstNode);
		CheckDefinitionForExportMetadata(FuncId._Function, AstNode);
		break;
	}
	default:
		break;
	}

	AstNode.VisitChildren(*this);
}

void FVerseExportMetadataVisitor::CheckDefinitionForExportMetadata(
	const uLang::CDefinition& Definition,
	const uLang::CAstNode& UseNode)
{
	using namespace uLang;

	const CDefinition& DefinitionAccessibilityRoot = Definition.GetDefinitionAccessibilityRoot();
	const uLang::TArray<SAttribute> Attrs = DefinitionAccessibilityRoot.GetAttributes().FindAttributes(_ExportMetadataClass, *_Program);

	// Resolved once and reused for both diagnostic locus and SnippetPath. May be
	// null; SGlitchLocus handles that as "no location" and we substitute an empty
	// SnippetPath on the emit path.
	const Verse::Vst::Node* MappedVstNode = UseNode.GetMappedVstNode();

	for (const SAttribute& Attr : Attrs)
	{
		// Archetype instantiation is enforced -- <computes> invocations have their RHS
		// args evaluated away at this point so the literals would be unreachable.
		const CExprArchetypeInstantiation* Arch = AsNullable<CExprArchetypeInstantiation>(Attr._Expression);
		if (!Arch)
		{
			continue;
		}
		++AttributesExtracted;

		uLang::TOptional<CUTF8String> CategoryOpt;
		uLang::TOptional<CUTF8String> KeyOpt;
		uLang::TOptional<CUTF8String> ValueOpt;

		auto ExtractFromExpr = [&](const CExpressionBase& Expr)
		{
			const CExprDefinition* Def = AsNullable<CExprDefinition>(&Expr);
			if (!Def)
			{
				return;
			}
			const CSymbol FieldName = GetFieldName(*Def);
			const CUTF8StringView FieldNameView = FieldName.AsStringView();
			if      (FieldNameView == "Category") { CategoryOpt = GetStringFieldValue(*Def); }
			else if (FieldNameView == "Key")      { KeyOpt      = GetStringFieldValue(*Def); }
			else if (FieldNameView == "Value")    { ValueOpt    = GetStringFieldValue(*Def); }
		};

		for (const TSRef<CExpressionBase>& Arg : Arch->Arguments())
		{
			ExtractFromExpr(*Arg);
		}
		for (const TSRef<CExpressionBase>& BodyExpr : Arch->_BodyAst.Exprs())
		{
			ExtractFromExpr(*BodyExpr);
		}

		// Validate field presence + literal-ness. Empty TOptional means the field
		// was either missing entirely or the RHS was not a string literal -- both
		// are author errors and should surface a diagnostic. Category and Key
		// additionally require a non-empty value (they're the dedup identity);
		// Value may legitimately be empty (V1 mutator pattern).
		bool bMalformed = false;
		auto ReportMalformed = [&](const char* Msg)
		{
			_Diagnostics.AppendGlitch(
				SGlitchResult(EDiagnostic::ErrSemantic_ExportMetadataMalformed, Msg),
				SGlitchLocus(MappedVstNode));
			bMalformed = true;
		};
		if (!CategoryOpt.IsSet() || CategoryOpt->IsEmpty())
		{
			ReportMalformed("@export_metadata Category must be a non-empty string literal.");
		}
		if (!KeyOpt.IsSet() || KeyOpt->IsEmpty())
		{
			ReportMalformed("@export_metadata Key must be a non-empty string literal.");
		}
		if (!ValueOpt.IsSet())
		{
			ReportMalformed("@export_metadata Value must be a string literal (empty value is OK).");
		}
		if (bMalformed)
		{
			continue;
		}

		CUTF8String Category = MoveTemp(*CategoryOpt);
		CUTF8String Key      = MoveTemp(*KeyOpt);
		CUTF8String Value    = MoveTemp(*ValueOpt);

		auto ValidatePayloadField = [&](const char* FieldName, const CUTF8String& FieldValue) -> bool
		{
			const CUTF8StringView View = FieldValue.ToStringView();
			const int32 Len = View.ByteLen();
			for (int32 I = 0; I < Len; ++I)
			{
				if (View[I] == '|')
				{
					_Diagnostics.AppendGlitch(
						SGlitchResult(
							EDiagnostic::ErrSemantic_ExportMetadataFieldContainsDelimiter,
							CUTF8String("@export_metadata field `%s` must not contain '|'. Value: '%s'.", FieldName, FieldValue.AsCString())),
						SGlitchLocus(MappedVstNode));
					return false;
				}
			}
			return true;
		};
		if (!ValidatePayloadField("Category", Category)) { continue; }
		if (!ValidatePayloadField("Key",      Key))      { continue; }
		if (!ValidatePayloadField("Value",    Value))    { continue; }

		const CUTF8String SnippetPath = MappedVstNode ? MappedVstNode->GetSnippetPath() : CUTF8String();
		UE_LOG(LogVerseExportMetadata, Verbose,
			TEXT("[VerseExportMetadataInjection] EMIT Category='%hs' Key='%hs' Value='%hs' SnippetPath='%hs'"),
			Category.AsCString(), Key.AsCString(), Value.AsCString(), SnippetPath.AsCString());
		_Diagnostics.AppendExportedMetadata(
			MoveTemp(Category), MoveTemp(Key), MoveTemp(Value),
			SnippetPath);
	}
}

bool FVerseExportMetadataInjection::Ingest(
	const uLang::SIntraSemInjectArgs& Args,
	const uLang::SProgramContext& ProgramContext,
	const uLang::SBuildContext& BuildContext)
{
	using namespace uLang;

	// Invariant: this injection is only registered when Verse.UseExportMetadata was
	// true at FSolarisIde construction. If we got here with the CVar cleared, either
	// someone toggled it at runtime (the CVar is startup-only -- restart to apply) or
	// the gating in SolarisLoadCompilerModule / FSolarisIde diverged from this guard.
	if (!ULANG_ENSURE(Verse::CVarUseExportMetadata.GetValueOnAnyThread()))
	{
		return /*bHaltCompilation=*/false;
	}

	// Only run after the Code pass when all expressions are resolved.
	if (Args._InjectionPass != ESemanticPass::SemanticPass_Code)
	{
		return /*bHaltCompilation=*/false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FVerseExportMetadataInjection::Ingest);
	const uint64 StartCycles = FPlatformTime::Cycles64();

	const TSRef<CSemanticProgram>& SemanticProgram = Args._Program;

	// Pre-scan: collect user packages. If none, skip the standard-lib lookup -- many
	// sub-compiles (e.g. .versetest assert bodies) don't pull /Verse.org/Diagnostics
	// into scope, so the lookup would fail. Only fail loudly when user code exists
	// without the standard lib (real bug).
	uLang::TArray<const CAstPackage*> UserPackages;
	int32 PackagesSkipped = 0;
	for (const CAstCompilationUnit* CompilationUnit : SemanticProgram->_AstProject->OrderedCompilationUnits())
	{
		for (const CAstPackage* Package : CompilationUnit->Packages())
		{
			// uLang:: qualification required: UE has a global ::EVerseScope that collides on Horde.
			if (Package->_VerseScope == uLang::Cases<uLang::EVerseScope::PublicUser, uLang::EVerseScope::InternalUser>)
			{
				UserPackages.Add(Package);
			}
			else
			{
				++PackagesSkipped;
			}
		}
	}

	if (UserPackages.IsEmpty())
	{
		return /*bHaltCompilation=*/false;
	}

	CClass* ExportMetadataClass = SemanticProgram->FindDefinitionByVersePath<CClass>("/Verse.org/Diagnostics/export_metadata");
	if (!ULANG_ENSURE(ExportMetadataClass))
	{
		BuildContext._Diagnostics->AppendGlitch(SGlitchResult(
			EDiagnostic::ErrSemantic_Internal,
			"Unable to find /Verse.org/Diagnostics/export_metadata. The Verse standard library may not have loaded correctly."));
		return /*bHaltCompilation=*/false;
	}

	FVerseExportMetadataVisitor Visitor(SemanticProgram, *BuildContext._Diagnostics, ExportMetadataClass);
	for (const CAstPackage* Package : UserPackages)
	{
		Package->VisitChildren(Visitor);
	}

	const double ElapsedMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - StartCycles);
	UE_LOG(LogVerseExportMetadata, Display,
		TEXT("[VerseExportMetadataInjection] Ingest: %.3fms -- pkgs visited=%d skipped=%d, nodes=%d, attrs extracted=%d"),
		ElapsedMs, UserPackages.Num(), PackagesSkipped, Visitor.NodesVisited, Visitor.AttributesExtracted);

	return /*bHaltCompilation=*/false;
}
