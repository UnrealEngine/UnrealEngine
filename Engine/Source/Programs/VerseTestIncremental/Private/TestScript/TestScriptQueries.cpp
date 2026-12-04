// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestScript/TestScriptQueries.h"

#include "Compiler/FilterQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Containers/Array.h"
#include "Memory/MemoryView.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/TextRange.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Glitch.h"
#include "Compiler/Legacy/SourceProject/UploadedAtFNVersion.h"
#include "Compiler/Legacy/SourceProject/VerseVersion.h"
#include "Compiler/Legacy/Syntax/VstNode.h"
#include "Compiler/Legacy/Syntax/vsyntax_types.h"

#include <cstdlib>

// 1 - initial version
static constexpr uint32 GTestAssertTextQueryVersion = 1;

// 1 - initial version
// 2 - filters the script for the Verse VM
static constexpr uint32 GTestScriptQueryVersion = 2;

static void RegisterTestScriptQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&TestAssertTextQuery, "TestAssertTextQuery")
		.SetVersion(GTestAssertTextQueryVersion);

	Session.RegisterQuery(&TestScriptQuery, "TestScriptQuery")
		.SetVersion(GTestScriptQueryVersion);
}
static const FQueryRegistrar GTestScriptQueriesRegistrar(&RegisterTestScriptQueries);

static bool HoldsOnlyStrings(const VerseLegacy::Verse::Vst::Clause& Clause)
{
	for (const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Node>& Child : Clause.GetChildren())
	{
		if (!Child->IsA<VerseLegacy::Verse::Vst::StringLiteral>())
		{
			return false;
		}
	}
	return true;
}

void TestAssertTextQuery(IQueryContext& Context, FOutputHandleUntyped OutHandle, TQueryHandle<FParsedSnippet> Script, uint32 ClauseIndex)
{
	using namespace VerseLegacy::Verse::Vst;

	const FParsedSnippet* Parsed = Script.Get();
	const Node* ClauseNode = Parsed->Vst._Nodes.IsValidIndex(static_cast<int32>(ClauseIndex)) ? Parsed->Vst._Nodes[static_cast<int32>(ClauseIndex)] : nullptr;
	if (ClauseNode == nullptr || !ClauseNode->IsA<Clause>() || !HoldsOnlyStrings(ClauseNode->As<Clause>()))
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	TArray64<uint8> Bytes;
	for (const TNodeRef<Node>& Child : ClauseNode->GetChildren())
	{
		const uLang::CUTF8String& Value = Child->As<StringLiteral>().GetStringValue();
		Bytes.Append(reinterpret_cast<const uint8*>(Value.AsCString()), static_cast<int64>(Value.ByteLen()));
	}
	OutHandle.FinalizeBytes(MoveTemp(Bytes));
}

// The codes an error assert names in its parentheses
struct FExpectedCodes
{
	// `_`: any glitches at all
	bool bAny = false;
	TArray<uint16> Codes;
};

static bool IsCodesWildcard(const VerseLegacy::Verse::Vst::Node& CodeNode)
{
	if (!CodeNode.IsA<VerseLegacy::Verse::Vst::Identifier>())
	{
		return false;
	}
	const VerseLegacy::Verse::Vst::Identifier& Identifier = CodeNode.As<VerseLegacy::Verse::Vst::Identifier>();
	return !Identifier.IsQualified() && Identifier.GetSourceText() == "_";
}

// False for a list the Legacy runner rejects
static bool ReadExpectedCodes(const VerseLegacy::Verse::Vst::Clause& CodesClause, FExpectedCodes& OutExpected)
{
	using namespace VerseLegacy::Verse::Vst;

	if (CodesClause.GetChildCount() == 0)
	{
		return false;
	}
	if (CodesClause.GetChildCount() == 1 && IsCodesWildcard(*CodesClause.GetChildren()[0]))
	{
		OutExpected.bAny = true;
		return true;
	}

	for (const TNodeRef<Node>& CodeNode : CodesClause.GetChildren())
	{
		if (!CodeNode->IsA<IntLiteral>())
		{
			return false;
		}
		const uLang::CUTF8String& Digits = CodeNode->As<IntLiteral>().GetStringValue();
		char* End = nullptr;
		const long long Value = ::strtoll(Digits.AsCString(), &End, 0);
		if (Value < 0 || Value > MAX_uint16 || End - Digits.AsCString() != Digits.ByteLen())
		{
			return false;
		}
		OutExpected.Codes.Add(static_cast<uint16>(Value));
	}
	return true;
}

// What parsing the strings of TextClause reports. The text is a snippet of its own, parsed as the Legacy runner does: without a package.
static TArray<FGlitchRecord> ParseAssertText(IQueryContext& Context, const TQueryHandle<FParsedSnippet>& Script, const VerseLegacy::Verse::Vst::Clause& TextClause, const uLang::CUTF8String& Path)
{
	const int32 ClauseIndex = Script.Get()->Vst._Nodes.IndexOfByKey(static_cast<const VerseLegacy::Verse::Vst::Node*>(&TextClause));
	check(ClauseIndex != INDEX_NONE);

	const TQueryHandleUntyped Text = Context.Execute(TestAssertTextQuery, Script, static_cast<uint32>(ClauseIndex));
	const FParseSettings Settings{VerseLegacy::Verse::Version::Default, VerseLegacy::VerseFN::UploadedAtFNVersion::Latest};
	return Context.Execute(ParseSnippetQuery, Text, Path, Settings).Get()->Glitches;
}

// The source text of a clause, as ClauseToStringView of the Legacy runner
static uLang::CUTF8StringView GetClauseText(const uLang::CUTF8StringView& Source, const VerseLegacy::Verse::Vst::Clause& Clause, bool& bOutBraced)
{
	uLang::CUTF8StringView Text = VerseLegacy::TextRangeToStringView(Source, Clause.Whence());

	bOutBraced = Text.StartsWith("{") && Text.EndsWith("}");
	if (bOutBraced)
	{
		Text = Text.SubView(1, Text.ByteLen() - 2);
	}
	else if (Text.StartsWith(":"))
	{
		Text = Text.SubViewTrimBegin(1);
	}

	if (Text.StartsWith("\r\n"))
	{
		Text = Text.SubViewTrimBegin(2);
	}
	else if (Text.StartsWith("\n"))
	{
		Text = Text.SubViewTrimBegin(1);
	}
	return Text;
}

static uLang::CUTF8String WithUnixLineEndings(const uLang::CUTF8StringView& Text)
{
	uLang::CUTF8StringBuilder Builder;
	const uLang::UTF8Char* Data = Text.Data();
	const int32 Num = Text.ByteLen();
	int32 Begin = 0;
	for (int32 Index = 0; Index + 1 < Num; ++Index)
	{
		if (Data[Index] == '\r' && Data[Index + 1] == '\n')
		{
			Builder.Append(Text.SubView(Begin, Index - Begin));
			Begin = Index + 1;
		}
	}
	Builder.Append(Text.SubView(Begin, Num - Begin));
	return Builder.MoveToString();
}

static FTestAssertResult& AddAssert(FTestScriptResult& Result, const uLang::CUTF8String& MacroName, const VerseLegacy::Verse::Vst::Macro& MacroNode)
{
	FTestAssertResult& Assert = Result.Asserts.AddDefaulted_GetRef();
	Assert.Macro = MacroName;
	Assert.Row = MacroNode.Whence().BeginRow();
	Assert.Column = MacroNode.Whence().BeginColumn();
	return Assert;
}

void TestScriptQuery(IQueryContext& Context, TOutputHandle<FTestScriptResult> OutHandle, uLang::CUTF8String Path)
{
	using namespace VerseLegacy::Verse::Vst;

	FTestScriptResult Result;
	Result.Path = Path;

	// The script is parsed as a snippet of the package the Legacy runner makes for it: newest version, not user code,
	// so filtered, for the Verse VM.
	const TQueryHandleUntyped Text = Context.ReadFile(Path);
	const FParseSettings ScriptSettings{VerseLegacy::Verse::Version::LatestUnstable, VerseLegacy::VerseFN::UploadedAtFNVersion::Latest};
	const FVstFilterSettings FilterSettings;
	const TQueryHandle<FParsedSnippet> Script = Context.Execute(FilterSnippetQuery, Context.Execute(ParseSnippetQuery, Text, Path, ScriptSettings), FilterSettings);
	const FParsedSnippet* Parsed = Script.Get();
	Result.Glitches = Parsed->Glitches;

	if (Parsed->HasErrors())
	{
		OutHandle.Finalize(MoveTemp(Result));
		return;
	}

	// The positions in the Vst count from after the byte order mark
	FMemoryView Bytes = Text.GetBytes();
	const uint8* Data = static_cast<const uint8*>(Bytes.GetData());
	if (Bytes.GetSize() >= 3 && Data[0] == 0xef && Data[1] == 0xbb && Data[2] == 0xbf)
	{
		Bytes = Bytes.RightChop(3);
	}
	const uLang::CUTF8StringView Source(static_cast<const char*>(Bytes.GetData()), static_cast<size_t>(Bytes.GetSize()));

	for (const TNodeRef<Node>& TopLevelNode : Parsed->Vst._Root->GetChildren())
	{
		if (!TopLevelNode->IsA<Macro>())
		{
			continue;
		}
		const Macro& MacroNode = TopLevelNode->As<Macro>();
		const Identifier* MacroIdentifier = MacroNode.GetName()->AsNullable<Identifier>();
		if (MacroIdentifier == nullptr)
		{
			continue;
		}
		const uLang::CUTF8String& MacroName = MacroIdentifier->GetSourceText();

		// A macro of another shape is an error of the script, which the Legacy runner reports and does not run.
		if (MacroName == "assert_valid_syntax")
		{
			if (MacroNode.GetChildCount() == 2 && MacroNode.GetClause(0)->GetChildCount() != 0 && HoldsOnlyStrings(*MacroNode.GetClause(0)))
			{
				FTestAssertResult& Assert = AddAssert(Result, MacroName, MacroNode);
				Assert.Glitches = ParseAssertText(Context, Script, *MacroNode.GetClause(0), Path);
				Assert.bPassed = Assert.Glitches.IsEmpty();
			}
		}
		else if (MacroName == "assert_syntax_error")
		{
			FExpectedCodes Expected;
			if (MacroNode.GetChildCount() == 3
				&& MacroNode.GetClause(0)->GetTag<VerseLegacy::vsyntax::res_t>() == VerseLegacy::vsyntax::res_of
				&& MacroNode.GetClause(1)->GetTag<VerseLegacy::vsyntax::res_t>() == VerseLegacy::vsyntax::res_none
				&& MacroNode.GetClause(1)->GetChildCount() != 0
				&& ReadExpectedCodes(*MacroNode.GetClause(0), Expected)
				&& HoldsOnlyStrings(*MacroNode.GetClause(1)))
			{
				FTestAssertResult& Assert = AddAssert(Result, MacroName, MacroNode);
				Assert.Glitches = ParseAssertText(Context, Script, *MacroNode.GetClause(1), Path);

				TArray<uint16> Codes;
				for (const FGlitchRecord& Glitch : Assert.Glitches)
				{
					Codes.Add(VerseLegacy::GetDiagnosticInfo(static_cast<VerseLegacy::EDiagnostic>(Glitch.Id)).ReferenceCode);
				}
				Assert.bPassed = Expected.bAny ? !Codes.IsEmpty() : Codes == Expected.Codes;
			}
		}
		else if (MacroName == "assert_roundtrip")
		{
			const bool bSameText = MacroNode.GetChildCount() == 2
				&& MacroNode.GetClause(0)->GetTag<VerseLegacy::vsyntax::res_t>() == VerseLegacy::vsyntax::res_none;
			const bool bGivenText = MacroNode.GetChildCount() == 3
				&& MacroNode.GetClause(0)->GetTag<VerseLegacy::vsyntax::res_t>() == VerseLegacy::vsyntax::res_of
				&& MacroNode.GetClause(1)->GetTag<VerseLegacy::vsyntax::res_t>() == VerseLegacy::vsyntax::res_none;
			if (bSameText || bGivenText)
			{
				bool bBraced = false;
				bool bExpectedBraced = false;
				const uLang::CUTF8StringView ClauseText = GetClauseText(Source, *MacroNode.GetClause(0), bBraced);
				const uLang::CUTF8StringView ExpectedText = bGivenText ? GetClauseText(Source, *MacroNode.GetClause(1), bExpectedBraced) : ClauseText;

				// A copy, as the snippet belongs to its handle. The macro is not printed, so neither are the newlines before its first child.
				const TNodeRef<Clause> PrintedClause = MacroNode.GetClause(0)->CloneNode().As<Clause>();
				if (PrintedClause->GetChildCount() != 0)
				{
					PrintedClause->AccessChildren()[0]->SetNumNewLinesBefore(0);
				}

				const uLang::CUTF8String Printed = WithUnixLineEndings(VerseLegacy::Verse::PrettyPrintClause(PrintedClause, 0, bBraced ? "; " : ""));
				const uLang::CUTF8String Expected = WithUnixLineEndings(ExpectedText);
				if (Printed != Expected)
				{
					// The Legacy runner reports it on the script
					Result.Glitches.Add(MakeGlitchRecord(VerseLegacy::SGlitch(
						VerseLegacy::SGlitchResult(VerseLegacy::EDiagnostic::ErrSemantic_Internal, uLang::CUTF8String("assert_roundtrip produced:\n'%s'\nbut expected:\n'%s'", Printed.AsCString(), Expected.AsCString())),
						VerseLegacy::SGlitchLocus(&MacroNode))));
				}

				FTestAssertResult& Assert = AddAssert(Result, MacroName, MacroNode);
				Assert.Printed = Printed;
				Assert.bPassed = Printed == Expected;
			}
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}
