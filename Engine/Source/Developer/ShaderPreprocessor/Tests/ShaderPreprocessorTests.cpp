// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "stb_preprocess/cond_expr.h"
#include "stb_preprocess/preprocessor.h"
#include "stb_preprocess/stb_alloc.h"
#include "Containers/AnsiString.h"
#include "Misc/CString.h"
#include "ShaderSource.h"
#include "TestHarness.h"
#include "Tests/CheckScope.h"

int TestEvaluate(const char* Expression, int& Result)
{
	return evaluate_integer_constant_expression(const_cast<char*>(Expression), &Result);
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpression", "[EditorContext][EngineFilter]")
{
	int Result;
	CHECK(TestEvaluate("4+3*2", Result) == 10);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4+3*2==10", Result) == 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4-3*2", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-4/2u", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4u-5", Result) == -1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4U-5", Result) == -1);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("10000000000000000000000", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("0xffffffff+1", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("0xffffffff*2", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("-2147483647 - 2", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1+=1", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("1+(", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("(1+", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	CHECK(TestEvaluate("2/1", Result) == 2);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 || 1/0", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("0 || 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 && 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("0 && 1/0", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("0 ? 1/0 : 2/1", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("1 ? 1/0 : 2/1", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("0 ? 2/1 : 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 ? 2/1 : 1/0", Result);
	CHECK(Result == CE_RESULT_ok);

	// Negating INT_MIN has no representable result. Note that the literal 2147483648 is itself out of
	// range, so INT_MIN has to be built by subtraction rather than written directly.
	TestEvaluate("-(-2147483647 - 1)", Result);
	CHECK(Result == CE_RESULT_overflow);
	CHECK(TestEvaluate("-(-2147483647)", Result) == 2147483647);
	CHECK(Result == CE_RESULT_ok);

	// INT_MIN / -1 has no representable quotient. The remainder is mathematically zero, so it is
	// reported as a value rather than an error, even though the same instruction computes both.
	TestEvaluate("(-2147483647 - 1) / -1", Result);
	CHECK(Result == CE_RESULT_overflow);
	CHECK(TestEvaluate("(-2147483647 - 1) % -1", Result) == 0);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("(-2147483647 - 1) / 2", Result) == -1073741824);
	CHECK(Result == CE_RESULT_ok);

	// Shift counts must be at least zero and less than the width of the type.
	TestEvaluate("1 << 32", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 << 64", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 >> 32", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 << -1", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 >> -1", Result);
	CHECK(Result == CE_RESULT_overflow);

	// In-range shifts still evaluate, including ones that move bits into or out of the sign bit.
	CHECK(TestEvaluate("1 << 0", Result) == 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("1 << 31", Result) == -2147483647 - 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-1 << 1", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-8 >> 2", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("1 << 3 >> 2", Result) == 2);
	CHECK(Result == CE_RESULT_ok);

	// A floating-point literal is a syntax error wherever it appears. The lexer used to flag it without
	// advancing past it, and relied on the parser giving up; it now consumes the whole pp-number, so the
	// result must be the same clean syntax error regardless of what follows the literal.
	TestEvaluate("0.5", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("0.", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("0.5 + 1", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("1 + 0.5", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("(0.5)", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("1 ? 0.5 : 2", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("0.5 || 1", Result);
	CHECK(Result == CE_RESULT_syntax_error);
}


const ANSICHAR* TestLoadFile(const ANSICHAR* Filename, void* RawContext, size_t* OutLength)
{
	const FShaderSource::FViewType* View = reinterpret_cast<const FShaderSource::FViewType*>(RawContext);
	*OutLength = View->Len();
	return View->GetData();
}

void TestFreeFile(const ANSICHAR* Filename, const ANSICHAR* Contents, void* RawContext)
{
	// noop, no files are loaded for these tests but preprocessor calls the freefile callback unconditionally
}

// What the custom macro handler was handed. Only tests that register a custom macro touch this.
struct FCustomMacroHandlerState
{
	FAnsiString InvocationText;
	int NumInvocations = 0;
	// Set if the invocation text contained the preprocessor's private re-expansion marker.
	bool bSawInternalMarker = false;
	// Return the text as given instead of substituting; the preprocessor then rescans it.
	bool bEchoInvocationText = false;
};

static FCustomMacroHandlerState GCustomMacroHandler;

// the callback contract requires 15 readable bytes past the NUL for SSE reads
static ANSICHAR GCustomMacroSubstitution[64] = "CUSTOM_SUBSTITUTION";

const ANSICHAR* TestCustomMacroBegin(const ANSICHAR* OriginalText, void* RawContext)
{
	++GCustomMacroHandler.NumInvocations;
	GCustomMacroHandler.InvocationText = OriginalText;

	// 0x01 is the preprocessor's private re-expansion marker; a handler must never see it
	if (strchr(OriginalText, '\x01') != nullptr)
	{
		GCustomMacroHandler.bSawInternalMarker = true;
	}

	return GCustomMacroHandler.bEchoInvocationText ? OriginalText : GCustomMacroSubstitution;
}

void TestCustomMacroEnd(const ANSICHAR* OriginalText, void* RawContext, const ANSICHAR* SubstitutionText)
{
	// noop, the assertions are all on what begin was handed
}

struct FPreprocessTestResult
{
	char* Source = nullptr;
	int NumDiagnostics = 0;
	pp_diagnostic* Diagnostics = nullptr;
	~FPreprocessTestResult()
	{
		preprocessor_file_free(Source, Diagnostics);
	}
};

// Registers the custom macros for a test and resets the handler state. Custom macros can only be
// supplied as predefined macros.
struct FCustomMacroScope
{
	static constexpr int NumMacros = 2;

	stb_arena MacroArena = { 0 };
	macro_definition* Macros[NumMacros] = {};

	FCustomMacroScope()
	{
		GCustomMacroHandler = FCustomMacroHandlerState();
		// CustomText pre-expands its arguments, as ShaderPrint does; CustomRaw does not
		Macros[0] = pp_define_custom_macro(&MacroArena, "CustomText", 1);
		Macros[1] = pp_define_custom_macro(&MacroArena, "CustomRaw", 0);
	}

	~FCustomMacroScope()
	{
		stb_arena_free(&MacroArena);
	}
};

// The view variant exists so a test can control the bytes past the view's end: FShaderSource always
// zero-fills its padding, and a test for end-of-file handling needs sentinel data there instead.
FPreprocessTestResult ExecutePreprocessTest(FShaderSource::FViewType SourceView, macro_definition** PredefinedMacros = nullptr, int NumPredefinedMacros = 0)
{
	FPreprocessTestResult Result;
	static bool bInitialized = false;
	if (!bInitialized)
	{
		// the custom macro callbacks only fire for macros passed in PredefinedMacros
		init_preprocessor(&TestLoadFile, &TestFreeFile, nullptr, &TestCustomMacroBegin, &TestCustomMacroEnd);
		bInitialized = true;
	}
	Result.Source = preprocess_file("preprocessor_test", &SourceView, PredefinedMacros, NumPredefinedMacros, &Result.Diagnostics, &Result.NumDiagnostics, nullptr, 0u);
	return Result;
}

FPreprocessTestResult ExecutePreprocessTest(const FShaderSource& Source, macro_definition** PredefinedMacros = nullptr, int NumPredefinedMacros = 0)
{
	return ExecutePreprocessTest(Source.GetView(), PredefinedMacros, NumPredefinedMacros);
}

bool ResultContains(const FPreprocessTestResult& Result, const char* Substring)
{
	if (Result.Source != nullptr)
	{
		return strstr(Result.Source, Substring) != nullptr;
	}
	return false;
}

// As ResultContains, but searching the whole reported size rather than stopping at a NUL. A scan that
// runs past the end of the source copies the source's NUL terminator into the output ahead of any
// out-of-bounds bytes, which hides those bytes from a C-string search.
bool ResultBufferContains(const FPreprocessTestResult& Result, const char* Substring)
{
	const int Size = preprocessor_file_size(Result.Source);
	const int SubstringLen = static_cast<int>(strlen(Substring));
	for (int Offset = 0; Offset + SubstringLen <= Size; ++Offset)
	{
		if (memcmp(Result.Source + Offset, Substring, SubstringLen) == 0)
		{
			return true;
		}
	}
	return false;
}

// Collapses every run of spaces and tabs to a single space and drops leading and trailing runs, so an
// expectation only has to say where the preprocessor puts a gap, not how wide it is. Line breaks are
// kept so an expectation cannot match across lines.
//
// Argument substitution pads the text it inserts, so TWOARG(a, b) yields "x =   a b ;". Collapsing
// keeps the presence of a gap significant: "pre_NaniteRaster" only matches if the paste really fused
// the tokens, since an unfused "pre_ NaniteRaster" keeps its space. Expectations below are therefore
// written with the padding the preprocessor actually emits; "int c3 = pre_M ;" is not a typo.
FAnsiString NormalizeWhitespace(const char* Text)
{
	FAnsiString Normalized;
	if (Text == nullptr)
	{
		return Normalized;
	}

	Normalized.Reserve(static_cast<int32>(strlen(Text)));

	bool bGapPending = false;
	for (const char* Cursor = Text; *Cursor != '\0'; ++Cursor)
	{
		const char Character = *Cursor;
		if (Character == ' ' || Character == '\t')
		{
			// no gap before the first character; a gap pending at the end is never emitted
			bGapPending = !Normalized.IsEmpty();
		}
		else
		{
			if (bGapPending)
			{
				Normalized.AppendChar(' ');
				bGapPending = false;
			}
			Normalized.AppendChar(Character);
		}
	}

	return Normalized;
}

// Returns an empty string if preprocessing produced no output.
FAnsiString NormalizeWhitespace(const FPreprocessTestResult& Result)
{
	return NormalizeWhitespace(Result.Source);
}

// Substrings are written in the normalized form, with single spaces.
bool NormalizedContains(const FAnsiString& Normalized, const char* Substring)
{
	return Normalized.Contains(Substring, ESearchCase::CaseSensitive);
}

// Exact match, for where extra tokens matter too, such as the text a custom macro handler was given.
bool NormalizedEquals(const FAnsiString& Normalized, const char* Expected)
{
	return strcmp(*Normalized, Expected) == 0;
}

bool HasDiagnosticContaining(const FPreprocessTestResult& Result, const char* Substring)
{
	for (int Index = 0; Index < Result.NumDiagnostics; ++Index)
	{
		if (Result.Diagnostics[Index].message != nullptr && strstr(Result.Diagnostics[Index].message, Substring) != nullptr)
		{
			return true;
		}
	}
	return false;
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionErrorReporting", "[EditorContext][EngineFilter]")
{
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	FShaderSource Source(ANSITEXTVIEW(
		"#" "if 0xFFFFFFFF+1 == 2\n"
		"#" "error \"Unreachable\n\""
		"#" "endif\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(Result.Diagnostics[0].where->line_number == 1);
    CHECK(HasDiagnosticContaining(Result, "Overflow"));
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionShiftOverflowReporting", "[EditorContext][EngineFilter]")
{
	// An out-of-range shift count used to be undefined behaviour that produced whatever the hardware
	// happened to do, silently and with no diagnostic; check that it is now reported.
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	FShaderSource Source(ANSITEXTVIEW(
		"#" "if 1 << 64\n"
		"#" "error \"Unreachable\n\""
		"#" "endif\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(Result.Diagnostics[0].where->line_number == 1);
    CHECK(HasDiagnosticContaining(Result, "Overflow"));
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionFloatLiteralReporting", "[EditorContext][EngineFilter]")
{
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	FShaderSource Source(ANSITEXTVIEW(
		"#" "if 0.5\n"
		"#" "error \"Unreachable\n\""
		"#" "endif\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(Result.Diagnostics[0].where->line_number == 1);
	CHECK(HasDiagnosticContaining(Result, "Syntax error"));
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionDeepNestingIsBounded", "[EditorContext][EngineFilter]")
{
	// The conditional-expression evaluator is recursive descent, so deeply nested input drove the recursion
	// until the stack overflowed. It now caps its recursion depth and reports a syntax error instead. The
	// expression is built at runtime so the nesting can far exceed the cap without an enormous literal, and
	// completing the call without crashing is itself the regression check.
	{
		FAnsiString Expression;
		const int32 Depth = 5000;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.AppendChar('(');
		}
		Expression.AppendChar('1');
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.AppendChar(')');
		}

		int Result = CE_RESULT_ok;
		evaluate_integer_constant_expression(const_cast<char*>(*Expression), &Result);
		CHECK(Result == CE_RESULT_syntax_error);
	}

	// A modestly nested expression stays under the cap and still evaluates to the correct value.
	{
		FAnsiString Expression;
		const int32 Depth = 20;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.AppendChar('(');
		}
		Expression.Append(ANSITEXTVIEW("2 + 3"));
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.AppendChar(')');
		}

		int Result = CE_RESULT_syntax_error;
		const int Value = evaluate_integer_constant_expression(const_cast<char*>(*Expression), &Result);
		CHECK(Result == CE_RESULT_ok);
		CHECK(Value == 5);
	}

	// The '?:' operator recurses through a different path than parentheses (ce_cond calls itself for each
	// branch, not descending through the unary handler), so it needs the same depth bound. A deeply nested
	// ternary must report a syntax error rather than overflowing the stack.
	{
		FAnsiString Expression;
		const int32 Depth = 5000;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.Append(ANSITEXTVIEW("1?"));
		}
		Expression.AppendChar('1');
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Expression.Append(ANSITEXTVIEW(":0"));
		}

		int Result = CE_RESULT_ok;
		evaluate_integer_constant_expression(const_cast<char*>(*Expression), &Result);
		CHECK(Result == CE_RESULT_syntax_error);
	}

	// A modestly nested ternary stays under the cap and still evaluates to the correct value.
	{
		int Result = CE_RESULT_syntax_error;
		const int Value = evaluate_integer_constant_expression(const_cast<char*>("1 ? 2 : 3 ? 4 : 5"), &Result);
		CHECK(Result == CE_RESULT_ok);
		CHECK(Value == 2);
	}
}

// #if and #elif share one evaluator, so an expression problem must produce the same class of diagnostic from
// either directive, naming the directive it came from. #elif used to collapse every failure into a generic
// syntax error.
TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionElifErrorReporting", "[EditorContext][EngineFilter]")
{
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 0\n"
			"#" "elif 0xFFFFFFFF+1 == 2\n"
			"#" "error \"Unreachable\n\""
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 2);
		CHECK(HasDiagnosticContaining(Result, "Overflow"));
		CHECK(HasDiagnosticContaining(Result, "'#elif'"));
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 0\n"
			"#" "elif 1/0\n"
			"#" "error \"Unreachable\n\""
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 2);
		CHECK(HasDiagnosticContaining(Result, "Division by zero"));
		CHECK(HasDiagnosticContaining(Result, "'#elif'"));
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 0\n"
			"#" "elif 0.5\n"
			"#" "error \"Unreachable\n\""
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 2);
		CHECK(HasDiagnosticContaining(Result, "Syntax error"));
		CHECK(HasDiagnosticContaining(Result, "'#elif'"));
	}

	{
		// and the #if side names its own directive; division by zero is the one kind the #if tests above don't cover
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 1/0\n"
			"#" "error \"Unreachable\n\""
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Division by zero"));
		CHECK(HasDiagnosticContaining(Result, "'#if'"));
	}
}

// pp_set_warning_mode is global state, so put the mode back when the scope ends. There is no getter, so the
// previous mode has to be named explicitly.
struct FWarningModeScope
{
	int Code;
	int PreviousMode;

	FWarningModeScope(int InCode, int Mode, int InPreviousMode)
		: Code(InCode)
		, PreviousMode(InPreviousMode)
	{
		pp_set_warning_mode(Code, Mode);
	}

	~FWarningModeScope()
	{
		pp_set_warning_mode(Code, PreviousMode);
	}
};

// A macro declared with an empty parameter list takes nothing, but the invocation still has to step over
// whatever sits between the parentheses. Anything other than an immediate ')' used to leave it unconsumed.
TEST_CASE("Shaders::ShaderPreprocessor::ZeroParameterMacroInvocation", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#define NOARGS() replaced\n"
		"int a = NOARGS();\n"
		"int b = NOARGS( );\n"
		"int L1 = __LINE__;\n"
		"int c = NOARGS(\n"
		"\n\n\n);\n"
		"int L2 = __LINE__;\n")); // Make sure line count stays in sync
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	CHECK(NormalizedContains(Normalized, "int a = replaced;"));
	CHECK(NormalizedContains(Normalized, "int b = replaced;"));
	// the newline inside the parentheses is consumed with them, so the expansion lands on one line
	CHECK(NormalizedContains(Normalized, "int c = replaced;"));
	// every parenthesis in the source belongs to the macro; none should survive into the output
	CHECK(ResultContains(Result, ")") == false);
	CHECK(ResultContains(Result, "int L1 = 4;"));
	CHECK(ResultContains(Result, "int L2 = 10;"));
}

TEST_CASE("Shaders::ShaderPreprocessor::UndefWithUnparseableName", "[EditorContext][EngineFilter]")
{
	{
		// The follow-on "not a defined macro name" report is suppressed by default, which is what hid the
		// duplicate; enable it so the test can see that a failed parse doesn't also produce it.
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "undef 123\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character '1' after '#undef'"));
		CHECK(HasDiagnosticContaining(Result, "not a defined macro name") == false);
	}

	{
		// a well-formed #undef of a macro that was never defined still reports, with the warning enabled
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "undef NEVER_DEFINED\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "not a defined macro name"));
	}

	{
		// and a well-formed #undef of a macro that exists reports nothing
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define GONE 1\n"
			"#" "undef GONE\n"
			"int x = GONE;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "int x = GONE;"));
	}
}

// #undef of an unknown name searches the macro table for a near miss and offers it as a suggestion. The
// search only runs when that report is enabled, which it is not by default, and when its severity is at or
// below the did-you-mean threshold, so every case here has to enable it first.
TEST_CASE("Shaders::ShaderPreprocessor::UndefDidYouMeanSuggestions", "[EditorContext][EngineFilter]")
{
	{
		// a single-character slip against a seven-character name is well inside the allowed distance
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MYMACRO 1\n"
			"#" "undef MYMACR0\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Tried to #undef 'MYMACR0'"));
		CHECK(HasDiagnosticContaining(Result, "Did you mean 'MYMACRO'?"));
	}

	{
		// names of three characters or fewer take the un-culled search, and get the tightest distance of one
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "define AC 1\n"
			"#" "undef AB\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Did you mean 'AC'?"));
	}

	{
		// nothing close enough, so the plain form of the report is used
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ALPHA 1\n"
			"#" "undef ZZZZZZZZ\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Tried to #undef 'ZZZZZZZZ', which is not a defined macro name."));
		CHECK(HasDiagnosticContaining(Result, "Did you mean") == false);
	}

	{
		// Names longer than the edit-distance scratch array are rejected by its bound rather than compared.
		// These are 90 characters differing only in the last, so they share a prefix and survive the quick
		// cull, which is what puts them into compute_edit_distance in the first place -- the input that used
		// to overflow its 81-element column array.
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "define "
			"ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ"
			"ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" " 1\n"
			"#" "undef "
			"ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ"
			"ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIJ" "ABCDEFGHIK" "\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "which is not a defined macro name."));
		CHECK(HasDiagnosticContaining(Result, "Did you mean") == false);
	}

	{
		// a name that was successfully undefined earlier reports that instead of searching for a near miss
		FWarningModeScope WarningMode(PP_RESULT_undef_of_undefined_macro, PP_RESULT_MODE_warning, PP_RESULT_MODE_no_warning);

		FShaderSource Source(ANSITEXTVIEW(
			"#" "define TEMPORARY 1\n"
			"#" "undef TEMPORARY\n"
			"#" "undef TEMPORARY\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "However, it was defined previously."));
		CHECK(HasDiagnosticContaining(Result, "Did you mean") == false);
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::DefinedWithInvalidOperand", "[EditorContext][EngineFilter]")
{
	{
		// used to report, then consume the ')' anyway and report a second time from the closing-paren check
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if defined()\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "expected macro name after keyword 'defined'"));
	}

	{
		// no operand at all: the unconditional copy used to take the NUL and read past the buffer
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if defined\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "expected macro name after keyword 'defined'"));
	}

	{
		// the well-formed spellings still evaluate
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define PRESENT 1\n"
			"#" "if defined(PRESENT) && defined ABSENT\n"
			"int wrong = 1;\n"
			"#" "elif defined(PRESENT)\n"
			"int right = 1;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "int right = 1;"));
		CHECK(ResultContains(Result, "int wrong") == false);
	}
}

// '#' in a function-like macro body must be followed by one of that macro's parameters. A '#' as the very
// last character of the body used to be kept as ordinary text instead of reporting.
TEST_CASE("Shaders::ShaderPreprocessor::StringifyWithoutParameter", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define F(a) #\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a parameter name to follow # character in definition of macro 'F'"));
	}

	{
		// the same body with a trailing space took the other path and already reported; it still must
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define F(a) # \n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a parameter name to follow # character in definition of macro 'F'"));
	}

	{
		// '#' followed by an identifier that isn't a parameter of this macro
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define G(a) #b\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a parameter name to follow # character in definition of macro 'G'"));
	}

	{
		// an object-like body is just tokens, so a bare '#' there is legal and must still be accepted
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define H #\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
	}

	{
		// and a real stringify still works
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define S(a) #a\n"
			"const char* s = S(hello);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "\"hello\""));
	}
}

// '##' pastes the tokens on either side of it, so it needs one on each side. A '##' ending the body used to
// be accepted, silently producing a paste with nothing to paste onto.
TEST_CASE("Shaders::ShaderPreprocessor::TokenPasteWithoutOperand", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define P(a) a##\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a token to follow '##' in definition of macro 'P'"));
	}

	{
		// trailing whitespace after the paste is still nothing to paste onto
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define P(a) a## \n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a token to follow '##' in definition of macro 'P'"));
	}

	{
		// pasting a parameter onto a literal token is legal, and the two must really fuse
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define Q(a) a##_suffix\n"
			"int Q(x);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "x_suffix"));
	}

	{
		// as is pasting two parameters together
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define R(a,b) a##b\n"
			"int R(x,y);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "xy"));
	}

	{
		// a body that opens with '##' has nothing on the left to paste onto
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define L(a) ##a\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a token to precede '##' in definition of macro 'L'"));
	}

	{
		// the body's leading whitespace is skipped before parsing, so this is the same case
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define L(a)    ##a\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a token to precede '##' in definition of macro 'L'"));
	}

	{
		// a literal token ahead of the paste is a valid left operand, and the two must really fuse
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define M(a) pre##a\n"
			"int M(x);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "prex"));
	}
}

// '##' fuses any two tokens, so only '#' requires a parameter as its operand. Chains whose right operand is
// an ordinary token used to be rejected with "Expected a parameter name to follow #".
TEST_CASE("Shaders::ShaderPreprocessor::TokenPasteChainOntoLiteral", "[EditorContext][EngineFilter]")
{
	{
		// the trailing operand is an ordinary token, not a parameter
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define C(a) a##b##c\n"
			"int C(x);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "xbc"));
	}

	{
		// two literals fused ahead of a parameter, a common spelling of a prefixing macro
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define P(a) pre##_##a\n"
			"int P(x);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "pre_x"));
	}

	{
		// a paste between two literals in a macro that takes no parameters at all
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define Z() a##b\n"
			"int Z();\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "ab"));
	}

	{
		// '#' still requires a parameter; only '##' accepts an ordinary token
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define S(a) a## #b\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Expected a parameter name to follow # character in definition of macro 'S'"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::InvalidCharErrors", "[EditorContext][EngineFilter]")
{
	{
		// EOF after #define
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character EOF"));
	}

	{
		// Invalid printable char in define param list
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH(abc,#) abc\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character '#'"));
	}

	{
		// Invalid non-printable char in define param list
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH(abc,\3) abc\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character value 3"));
	}

	{
		// Unexpected char after #if defined(
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH 1\n"
			"#" "if defined(BLAH*)\n"
			"#" "endif\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 2);
		CHECK(HasDiagnosticContaining(Result, "unexpected character '*'"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::BuiltinMacros", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"int A = __" "LINE__;\n"
		"int B = __" "COUNTER__;\n"
		"int C = __" "COUNTER__;\n"
	));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	CHECK(ResultContains(Result, "int A = 1"));
	CHECK(ResultContains(Result, "int B = 0"));
	CHECK(ResultContains(Result, "int C = 1"));
}

TEST_CASE("Shaders::ShaderPreprocessor::EmitLineDirective", "[EditorContext][EngineFilter]")
{
	// line directive will be emitted if 12 or more lines are removed due to an inactive preprocessor block
	// (otherwise the inactive code will be replaced with empty lines)
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define MYDIR 0\n"
		"#" "if MYDIR\n"
		"int A = 0;\n"
		"#" "endif\n"
		"#" "if MYDIR\n"
		"int B = 0;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"#" "endif\n"
		"int C = 0;\n"
	));

	// exactly two line directives will be emitted, one on the first line (done for all files) and one after the second inactive block (starting with the newline on line 18)
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	ANSICHAR* Directive = strstr(Result.Source, "#line");
	if (Directive)
	{
		CHECK(strstr(Directive, "1 \"preprocessor_test\"") != nullptr);
		ANSICHAR* NextDirective = strstr(Directive + 5, "#line");
		if (NextDirective)
		{
			CHECK(strstr(NextDirective, "18 \"preprocessor_test\"") != nullptr);
		}
		else
		{
			FAIL_CHECK("No second line directive found");
		}
	}
	else
	{
		FAIL_CHECK("No line directive found");
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::LineDirectiveStartsOutput", "[EditorContext][EngineFilter]")
{
	// The leading #line directive is written to an empty buffer, so there is no character ahead of it to
	// decide whether a newline is needed first. Reading one anyway put a blank line ahead of every file.
	FShaderSource Source(ANSITEXTVIEW(
		"int A = 0;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	REQUIRE(Result.Source != nullptr);
	CHECK(strncmp(Result.Source, "#line", 5) == 0);
}

TEST_CASE("Shaders::ShaderPreprocessor::LineDirectiveNumberIsRejectedIfNotPositive", "[EditorContext][EngineFilter]")
{
	// small negative: previously an out-of-bounds read of the digit table
	{
		FShaderSource Source = FShaderSource(ANSITEXTVIEW("float a;\n" "#" "line -5\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(HasDiagnosticContaining(Result, "Invalid #line line number"));
	};

	// large negative: previously a wild read that crashed
	{
		FShaderSource Source = FShaderSource(ANSITEXTVIEW("float a;\n" "#" "line -2000000000\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(HasDiagnosticContaining(Result, "Invalid #line line number"));
	}
	// INT_MAX and above are rejected by the upper bound
	{
		FShaderSource Source = FShaderSource(ANSITEXTVIEW("float a;\n" "#" "line 2147483647\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(HasDiagnosticContaining(Result, "Invalid #line line number"));
	}

	// Valid positive line numbers still work and are still emitted.
	{
		FShaderSource Source = FShaderSource(ANSITEXTVIEW("float a;\n" "#" "line 0\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "#line 0 \"preprocessor_test\""));
	}
	{
		FShaderSource Source(ANSITEXTVIEW("float a;\n" "#" "line 42\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "#line  42 \"preprocessor_test\""));
	}
	{
		FShaderSource Source(ANSITEXTVIEW("float a;\n" "#" "line 100 \"other.usf\"\n" "float b;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "#line 100 \"other.usf\""));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::EmptyMacroBody", "[EditorContext][EngineFilter]")
{
	// An object-like macro with no body expands to nothing, emitted as a single space so the tokens on
	// either side cannot paste together. Trailing whitespace after the name is not a body.
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define EMPTY\n"
		"#" "define EMPTY_WS   \n"
		"int a = 1 EMPTY + 2;\n"
		"int b = 1 EMPTY_WS + 2;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	CHECK(NormalizedContains(Normalized, "int a = 1 + 2;"));
	CHECK(NormalizedContains(Normalized, "int b = 1 + 2;"));
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentTrimming", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define CAT(a,b) a##b\n"
		"int CAT(foo , bar) = 0;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	REQUIRE(Result.Source != nullptr);
	CHECK(ResultContains(Result, "foobar"));
}

TEST_CASE("Shaders::ShaderPreprocessor::NestedMacroErrorNamesOuterMacro", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define INNER(a) a\n"
		"#" "define OUTER(x) x INNER(\n"
		"OUTER(1)\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	REQUIRE(Result.NumDiagnostics >= 1);
	CHECK(HasDiagnosticContaining(Result, "INNER"));
	CHECK(HasDiagnosticContaining(Result, "OUTER"));
}

TEST_CASE("Shaders::ShaderPreprocessor::UnterminatedTokenInMacroArgument", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(\"unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(x /* unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(x // unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}
}

// A literal still open when the file ends leaves the scanner in the string or char literal state, whose
// only exits are the matching quote and a backslash; end of file must exit them too, stopping the scan
// at the terminator and reporting the unclosed literal. Each source below plants a sentinel past its
// terminator, opening with the quote that lets a scan which reached it resume ordinary copying, so any
// bytes read past the end of the file land in the output where the checks can see them. The trailing
// zeroes keep the 15 readable bytes the loadfile contract requires past whichever NUL the scan stops at.
TEST_CASE("Shaders::ShaderPreprocessor::UnterminatedLiteralAtEndOfFile", "[EditorContext][EngineFilter]")
{
	{
		static const ANSICHAR SourceWithSentinel[] =
			"int before = 1;\n"
			"float bad = \"never closed\n"
			"int after = 2;\n"
			"\0" "\"~^~^~^" "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0";
		// the view ends at the first NUL, ahead of the sentinel
		FShaderSource::FViewType SourceView(SourceWithSentinel, static_cast<int32>(strlen(SourceWithSentinel)));
		FPreprocessTestResult Result = ExecutePreprocessTest(SourceView);
		CHECK_FALSE(ResultBufferContains(Result, "~^~^~^"));
		CHECK(Result.NumDiagnostics >= 1);
		CHECK(HasDiagnosticContaining(Result, "Unclosed string literal"));
	}

	{
		static const ANSICHAR SourceWithSentinel[] =
			"int before = 1;\n"
			"int stray = 1; ' \n"
			"int after = 2;\n"
			"\0" "'~^~^~^" "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0";
		FShaderSource::FViewType SourceView(SourceWithSentinel, static_cast<int32>(strlen(SourceWithSentinel)));
		FPreprocessTestResult Result = ExecutePreprocessTest(SourceView);
		CHECK_FALSE(ResultBufferContains(Result, "~^~^~^"));
		CHECK(Result.NumDiagnostics >= 1);
		CHECK(HasDiagnosticContaining(Result, "Unclosed character literal"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentIsEntirelyWhitespace", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define TWOARG(a,b) a b\n"
		"int x = TWOARG(/**/ /**/, 1);\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	REQUIRE(Result.Source != nullptr);
	CHECK(ResultContains(Result, "1"));
	CHECK_FALSE(ResultContains(Result, "TWOARG"));
}

TEST_CASE("Shaders::ShaderPreprocessor::IncorrectIdentifier", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
        "#define NORMAL_DEFINE 1\n"
        "#defineBAD_DEFINE_WITH_A_VERY_LONG_NAME_OVER_64_CHARACTERS_USED_TO_CAUSE_A_CRASH_SO_TEST_IT 1\n"
        "int x = NORMAL_DEFINE;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(HasDiagnosticContaining(Result, "Unrecognized preprocessor directive '#defineBAD_DEFINE_WITH_A_VERY_LONG_NAME_OVER_64_CHARACTERS_USED_'"));
}

// A directive is matched by hashing the sum of its characters modulo 32, so an identifier that merely
// starts with a directive name can land in that directive's slot. These check that such an identifier is
// rejected rather than being run as the directive it collided with.
TEST_CASE("Shaders::ShaderPreprocessor::DirectiveNameIsNotAPrefixMatch", "[EditorContext][EngineFilter]")
{
	{
		// "ifa_" sums to 399, and 399 % 32 is the "#if" slot. This used to be accepted as #if with " 0"
		// as its expression, silently discarding the block instead of reporting an unknown directive.
		FShaderSource Source(ANSITEXTVIEW(
			"#" "ifa_ 0\n"
			"int x = 1;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Unrecognized preprocessor directive '#ifa_'"));
	}

	{
		// "elsea_" sums to 617, and 617 % 32 is the "#else" slot. Run as #else this inverted the
		// conditional and emitted the second branch, and reported nothing at all: the whole identifier
		// had been consumed, so the directive's "expected end of line" check saw nothing after it.
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 0\n"
			"int inside = 1;\n"
			"#" "elsea_\n"
			"int outside = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		// an unknown directive inside a skipped block is ignored, as it should be, so nothing is reported
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "inside") == false);
		CHECK(ResultContains(Result, "outside") == false);
	}

	{
		// Trailing digits are part of the identifier. "#define2" used to scan as "#define" with a
		// leftover "2", which reported a confusing invalid-character error against the macro name.
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define2 FOO 1\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(HasDiagnosticContaining(Result, "Unrecognized preprocessor directive '#define2'"));
	}

	{
		// the real directives must still be recognised, including at the boundary the length test added
		FShaderSource Source(ANSITEXTVIEW(
			"#" "if 1\n"
			"int kept = 1;\n"
			"#" "else\n"
			"int dropped = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		CHECK(ResultContains(Result, "kept"));
		CHECK(ResultContains(Result, "dropped") == false);
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::SelfReferentialMacroExpansion", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define MaxNodes NaniteRaster.MaxNodes\n"
		"#" "define TmpMacro2(Arg)  TmpMacro(Arg)\n"
		"#" "define TmpMacro(Arg)   Arg\n"
		"uint A = MaxNodes;\n"
		"uint B = TmpMacro(MaxNodes);\n"
		"uint C = TmpMacro2(MaxNodes);\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	// MaxNodes expands exactly once however it reaches the output, including via a rescanned body
	CHECK(NormalizedContains(Normalized, "uint A = NaniteRaster.MaxNodes;"));
	CHECK(NormalizedContains(Normalized, "uint B = NaniteRaster.MaxNodes ;"));
	CHECK(NormalizedContains(Normalized, "uint C = NaniteRaster.MaxNodes ;"));
}

// The expected results below were cross-checked against clang's preprocessor.
TEST_CASE("Shaders::ShaderPreprocessor::MacroSelfReferenceThroughArguments", "[EditorContext][EngineFilter]")
{
	{
		// the body's own mention of MaxNodes is a distinct use and must still expand
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define TWO(a) a + MaxNodes\n"
			"uint D = TWO(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "uint D = NaniteRaster.MaxNodes + NaniteRaster.MaxNodes;"));
	}

	{
		// suppressing one argument's expansion must not suppress a sibling argument's
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define PAIR(a,b) a | b\n"
			"uint E = PAIR(MaxNodes, MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "uint E = NaniteRaster.MaxNodes | NaniteRaster.MaxNodes ;"));
	}

	{
		// suppression must survive an arbitrary number of rescans, not just one
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define M1(a) a\n"
			"#" "define M2(a) M1(a)\n"
			"#" "define M3(a) M2(a)\n"
			"uint t = M3(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "uint t = NaniteRaster.MaxNodes ;"));
	}

	{
		// the same applies to a self-referential function-like macro reached through an argument
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define WRAP(x) inner(WRAP(x))\n"
			"#" "define ID(a) a\n"
			"int u = ID(WRAP(1));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int u = inner(WRAP( 1 )) ;"));
	}

	{
		// independent uses on one line each expand once
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"uint w = ID(MaxNodes) + ID(MaxNodes) + MaxNodes;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized,
			"uint w = NaniteRaster.MaxNodes + NaniteRaster.MaxNodes + NaniteRaster.MaxNodes;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroSelfReferenceInConditionals", "[EditorContext][EngineFilter]")
{
	{
		// RECUR expands to itself, leaving an identifier the expression evaluator treats as zero
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define RECUR RECUR\n"
			"#" "if RECUR\n"
			"int m = 1;\n"
			"#" "else\n"
			"int m = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int m = 2;"));
	}

	{
		// same, but reaching the condition through a function-like macro's argument
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define VAL VAL\n"
			"#" "define ID(a) a\n"
			"#" "if ID(VAL)\n"
			"int m2 = 1;\n"
			"#" "else\n"
			"int m2 = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int m2 = 2;"));
	}

	{
		// a macro-expanded condition still evaluates arithmetically
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define TWO 2\n"
			"#" "define ID(a) a\n"
			"#" "if ID(TWO) + 1 == 3\n"
			"int m3 = 1;\n"
			"#" "else\n"
			"int m3 = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int m3 = 1;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroOperandsOfPastingAndStringify", "[EditorContext][EngineFilter]")
{
	{
		// a stringified argument is never macro-expanded
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define STR(a) #a\n"
			"const char* j = STR(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContains(Result, "\"MaxNodes\""));
	}

	{
		// pasting forms the macro name MaxNodes, which the rescan then expands
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define CAT(a,b) a##b\n"
			"int k = CAT(Max,Nodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int k = NaniteRaster.MaxNodes ;"));
	}

	{
		// only the first token of a ## operand is pasted; the remainder is rescanned as usual
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"#" "define CAT(a,b) a##b\n"
			"int k2 = CAT(pre_, ID(MaxNodes));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int k2 = pre_ID(NaniteRaster.MaxNodes) ;"));
	}
}

// In an already-expanded '##' operand, only the token the paste consumes loses its protection.
TEST_CASE("Shaders::ShaderPreprocessor::PastingAnAlreadyExpandedOperand", "[EditorContext][EngineFilter]")
{
	{
		// the paste consumes NaniteRaster, so the MaxNodes after it must survive un-expanded
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define CATIT(a,b) a##b\n"
			"#" "define RIGHT(a) CATIT(pre_, a)\n"
			"int c1 = RIGHT(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int c1 = pre_NaniteRaster.MaxNodes ;"));
	}

	{
		// the pasted token is a new one, so it is a fresh use and must still be expanded
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define pre_NaniteRaster SURPRISE\n"
			"#" "define CATIT(a,b) a##b\n"
			"#" "define RIGHT(a) CATIT(pre_, a)\n"
			"int c2 = RIGHT(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int c2 = SURPRISE.MaxNodes ;"));
	}

	{
		// same, with the protected token sitting at the very start of the operand
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define M M\n"
			"#" "define CATIT(a,b) a##b\n"
			"#" "define RIGHT(a) CATIT(pre_, a)\n"
			"int c3 = RIGHT(M);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int c3 = pre_M ;"));
	}

	{
		// the paste can also consume the token at the end of the left operand
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define CATIT(a,b) a##b\n"
			"#" "define LEFT(a) CATIT(a, _sfx)\n"
			"int c4 = LEFT(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int c4 = NaniteRaster.MaxNodes_sfx ;"));
	}

	{
		// and the token it forms there is a fresh use too
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define M M\n"
			"#" "define M_sfx EXPANDED\n"
			"#" "define CATIT(a,b) a##b\n"
			"#" "define LEFT(a) CATIT(a, _sfx)\n"
			"int c5 = LEFT(M);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int c5 = EXPANDED ;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::NestedMacroExpansion", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define X Y\n"
			"#" "define Y Z\n"
			"#" "define Z 42\n"
			"int n = X;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int n = 42;"));
	}

	{
		// a function-like macro's name without a following '(' is not an invocation
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define foo(x) [x]\n"
			"int o = foo(foo);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int o = [ foo ];"));
	}

	{
		// mutually recursive macros terminate rather than expanding forever (C17 6.10.3.4 example)
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define f(a) a*g\n"
			"#" "define g(a) f(a)\n"
			"int r = f(2)(9);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int r = 2 * 9 *g;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::VariadicMacroExpansion", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define LOG(fmt,...) printf(fmt, __" "VA_ARGS__)\n"
		"LOG(\"%d %d\", 1, 2);\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	CHECK(NormalizedContains(Normalized, "printf( \"%d %d\" , 1, 2 );"));
	// normalizing would hide a widened gap inside the literal, so check it raw as well
	CHECK(ResultContains(Result, "\"%d %d\""));
}

TEST_CASE("Shaders::ShaderPreprocessor::VariadicMacroExpansionWithEmptyVarArgs", "[EditorContext][EngineFilter]")
{
	{
		// empty __VA_ARGS__ behind a named argument
		FShaderSource Source(ANSITEXTVIEW(
			"#define F(a, ...) a __VA_ARGS__\n"
			"F(42)\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		// the named argument expands; the absent __VA_ARGS__ contributes nothing
		CHECK(NormalizedContains(Normalized, "42"));
	}
	{
		// the classic printf-style logging macro (clang extension automatically suppresses leading ',')
		// called with 0,1,2,3 variadic arguments
		FShaderSource Source(ANSITEXTVIEW(
			"#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)\n"
			"LOG(\"zero\")\n"
			"LOG(\"one: %d\", 1)\n"
			"LOG(\"two: %d %d\", 2, 3)\n"
			"LOG(\"three: %d %d %d\", 4, 5, 6)\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "printf( \"zero\" )")); // no trailing ','
		CHECK(NormalizedContains(Normalized, "printf( \"one: %d\" , 1 )"));
		CHECK(NormalizedContains(Normalized, "printf( \"two: %d %d\" , 2, 3 )"));
		CHECK(NormalizedContains(Normalized, "printf( \"three: %d %d %d\" , 4, 5, 6 )"));
	}

	{
		// the classic printf-style logging macro (with gcc/msvc extension to suppress leading ',')
		// called with 0,1,2,3 variadic arguments
		FShaderSource Source(ANSITEXTVIEW(
			"#define LOG(fmt, ...) printf(fmt, ## __VA_ARGS__)\n"
			"LOG(\"zero\")\n"
			"LOG(\"one: %d\", 1)\n"
			"LOG(\"two: %d %d\", 2, 3)\n"
			"LOG(\"three: %d %d %d\", 4, 5, 6)\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "printf( \"zero\" )")); // no trailing ','
		CHECK(NormalizedContains(Normalized, "printf( \"one: %d\" ,1 )"));
		CHECK(NormalizedContains(Normalized, "printf( \"two: %d %d\" ,2, 3 )"));
		CHECK(NormalizedContains(Normalized, "printf( \"three: %d %d %d\" ,4, 5, 6 )"));
	}

	{
		// actual pasting between argument and variadic macro
		// called with 0,1,2,3 variadic arguments
		FShaderSource Source(ANSITEXTVIEW(
			"#define VAL 42\n"
			"#define F(a, ...) a##__VA_ARGS__\n"
			"int a = F(0);\n"
			"int b = F(1, 2);\n"
			"int c = F(3, 4, 5);\n"
			"int d = F(6, 7, 8, 9);\n"
			"int e = F(1, VAL);\n"
			"int f = F(1, VAL, VAL);\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "int a = 0 ;"));
		CHECK(NormalizedContains(Normalized, "int b = 12;"));
		CHECK(NormalizedContains(Normalized, "int c = 34, 5;"));
		CHECK(NormalizedContains(Normalized, "int d = 67, 8, 9;"));
		CHECK(NormalizedContains(Normalized, "int e = 1VAL;"));
		CHECK(NormalizedContains(Normalized, "int f = 1VAL, 42;"));
	}


	{
		// In this case, __VA_ARGS__ should not eat the preceeding ','
		FShaderSource Source(ANSITEXTVIEW(
			"#define F(a, ...) f(a, g(__VA_ARGS__))\n"
			"F(0)\n"
			"F(1, 2)\n"
			"F(3, 4, 5)\n"
			"F(6, 7, 8, 9)\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "f( 0 , g( ))"));
		CHECK(NormalizedContains(Normalized, "f( 1 , g( 2 ))"));
		CHECK(NormalizedContains(Normalized, "f( 3 , g( 4, 5 ))"));
		CHECK(NormalizedContains(Normalized, "f( 6 , g( 7, 8, 9 ))"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentDeepNestingIsBounded", "[EditorContext][EngineFilter]")
{
	// Expanding a macro argument recurses through the preprocessor, so nested macro invocations inside an
	// argument recurse one level per nesting. A top-level invocation's argument is expanded in a mode the
	// general depth counter does not track, so 'I(I(I(...)))' nested deeply enough overflowed the stack. It
	// is now bounded by the macro nesting limit and diagnosed. The source is built at runtime so the nesting
	// can exceed the limit without a huge literal, and completing without crashing is the regression check.
	{
		FAnsiString Src(ANSITEXTVIEW("#" "define I(x) x\n"));
		const int32 Depth = 500;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Src.Append(ANSITEXTVIEW("I("));
		}
		Src.AppendChar('z');
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Src.AppendChar(')');
		}
		Src.AppendChar('\n');

		FShaderSource Source(FAnsiStringView(*Src, Src.Len()));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(HasDiagnosticContaining(Result, "nested more than"));
	}

	// A modest nesting depth stays under the limit and expands normally.
	{
		FAnsiString Src(ANSITEXTVIEW("#" "define J(x) x\n"));
		const int32 Depth = 10;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Src.Append(ANSITEXTVIEW("J("));
		}
		Src.Append(ANSITEXTVIEW("deep_ok"));
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Src.AppendChar(')');
		}
		Src.AppendChar('\n');

		FShaderSource Source(FAnsiStringView(*Src, Src.Len()));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(NormalizedContains(Normalized, "deep_ok"));
	}
}

// #pragma pack is the only directive whose text is macro-expanded and then re-parsed.
TEST_CASE("Shaders::ShaderPreprocessor::MacroExpandedDirective", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define MaxNodes NaniteRaster.MaxNodes\n"
		"#" "define ID(a) a\n"
		"#" "pragma pack(push, ID(MaxNodes))\n"
		"int pk = 1;\n"
		"#" "pragma pack(pop)\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	// expands once, with no sentinel left in the text the pragma parser sees
	CHECK(NormalizedContains(Normalized, "#pragma pack(push, NaniteRaster.MaxNodes )"));
	CHECK(NormalizedContains(Normalized, "int pk = 1;"));
	CHECK(NormalizedContains(Normalized, "#pragma pack(pop)"));
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentExpandedOnce", "[EditorContext][EngineFilter]")
{
	// __COUNTER__ increments per expansion, so it detects an argument being expanded more than once
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define ID(a) a\n"
		"int F1 = ID(__" "COUNTER__);\n"
		"int F2 = __" "COUNTER__;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	const FAnsiString Normalized = NormalizeWhitespace(Result);
	INFO(*Normalized);
	CHECK(NormalizedContains(Normalized, "int F1 = 0 ;"));
	CHECK(NormalizedContains(Normalized, "int F2 = 1;"));
}

// With preprocess_args_first, a self-referential argument is suppressed in text that leaves the
// preprocessor. The argument must expand exactly once, and the marker enforcing that must never
// reach the handler.
TEST_CASE("Shaders::ShaderPreprocessor::CustomMacroWithSelfReferentialArgument", "[EditorContext][EngineFilter]")
{
	{
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"int s1 = CustomText(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomText(NaniteRaster.MaxNodes)"));
		CHECK(NormalizedContains(Normalized, "int s1 = CUSTOM_SUBSTITUTION;"));
	}

	{
		// the invocation reaches the handler through another macro's argument
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"int s2 = ID(CustomText(MaxNodes));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomText(NaniteRaster.MaxNodes)"));
		CHECK(NormalizedContains(Normalized, "int s2 = CUSTOM_SUBSTITUTION ;"));
	}

	{
		// produced by another macro's body, so the marker lands mid-text rather than at the front
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define WRAP(x) CustomText(x)\n"
			"int s3 = WRAP(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomText( NaniteRaster.MaxNodes )"));
		CHECK(NormalizedContains(Normalized, "int s3 = CUSTOM_SUBSTITUTION;"));
	}

	{
		// a self-referential function-like macro as the argument
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define WRAP(x) inner(WRAP(x))\n"
			"int s4 = CustomText(WRAP(1));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomText( inner(WRAP( 1 )))"));
		CHECK(NormalizedContains(Normalized, "int s4 = CUSTOM_SUBSTITUTION;"));
	}

	{
		// suppressing one argument must not disturb a sibling argument
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"int s5 = CustomText(MaxNodes, MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomText(NaniteRaster.MaxNodes, NaniteRaster.MaxNodes)"));
		CHECK(NormalizedContains(Normalized, "int s5 = CUSTOM_SUBSTITUTION;"));
	}

	{
		// without preprocess_args_first the handler sees the invocation as written
		FCustomMacroScope CustomMacros;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"int s6 = ID(CustomRaw(MaxNodes));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK(GCustomMacroHandler.NumInvocations == 1);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedEquals(NormalizeWhitespace(*GCustomMacroHandler.InvocationText),
			"CustomRaw(MaxNodes)"));
		CHECK(NormalizedContains(Normalized, "int s6 = CUSTOM_SUBSTITUTION ;"));
	}
}

// A handler may return the text it was given, which the preprocessor then rescans. Suppression
// recorded while pre-expanding the arguments must still hold on that rescan.
TEST_CASE("Shaders::ShaderPreprocessor::CustomMacroEchoingItsInvocationText", "[EditorContext][EngineFilter]")
{
	{
		FCustomMacroScope CustomMacros;
		GCustomMacroHandler.bEchoInvocationText = true;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"int e1 = CustomText(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedContains(Normalized, "int e1 = CustomText(NaniteRaster.MaxNodes);"));
	}

	{
		FCustomMacroScope CustomMacros;
		GCustomMacroHandler.bEchoInvocationText = true;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define WRAP(x) CustomText(x)\n"
			"int e2 = WRAP(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedContains(Normalized, "int e2 = CustomText( NaniteRaster.MaxNodes );"));
	}

	{
		// the raw invocation was never expanded, so the rescan is the first and only expansion of it
		FCustomMacroScope CustomMacros;
		GCustomMacroHandler.bEchoInvocationText = true;
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"int e3 = CustomRaw(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source, CustomMacros.Macros, FCustomMacroScope::NumMacros);
		CHECK(Result.NumDiagnostics == 0);
		const FAnsiString Normalized = NormalizeWhitespace(Result);
		INFO(*Normalized);
		CHECK_FALSE(GCustomMacroHandler.bSawInternalMarker);
		CHECK(NormalizedContains(Normalized, "int e3 = CustomRaw(NaniteRaster.MaxNodes);"));
	}
}

// Registers some pre-defined macros to verify their handling
struct FPredefinedMacroScope
{
	static constexpr int NumMacros = 4;

	stb_arena MacroArena = { 0 };
	macro_definition* Macros[NumMacros] = {};

	FPredefinedMacroScope()
	{
        Macros[0] = pp_define(&MacroArena, "FOO 1");
		Macros[1] = pp_define(&MacroArena, "BAR 2");
        Macros[2] = pp_define(&MacroArena, "BAD1(a"); // should fail
        Macros[3] = pp_define(&MacroArena, "BAD(a,b    a + b"); // should fail
	}

	~FPredefinedMacroScope()
	{
		stb_arena_free(&MacroArena);
	}
};

TEST_CASE("Shaders::ShaderPreprocessor::TestBrokenPredfinedMacros", "[EditorContext][EngineFilter]")
{
    FCheckScope CheckScope("is malformed:"); // we want to catch these assertions
    FPredefinedMacroScope PredefinedMacros;
    // we expect these to be bad
    CHECK(PredefinedMacros.Macros[2] == nullptr);
    CHECK(PredefinedMacros.Macros[3] == nullptr);
    CHECK(CheckScope.GetCount() == 2); // make sure we got two malformed define assertions
    FShaderSource Source(ANSITEXTVIEW(
        "int A = FOO;\n"
        "int B = BAR;\n"
    ));
    FPreprocessTestResult Result = ExecutePreprocessTest(Source, PredefinedMacros.Macros, FPredefinedMacroScope::NumMacros);
    CHECK(Result.NumDiagnostics == 0);
    // make sure the well defined macros worked, even if the bad ones did not
    CHECK(ResultContains(Result, "int A = 1;"));
    CHECK(ResultContains(Result, "int B = 2;"));
}

#endif
